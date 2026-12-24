#!/usr/bin/python3

import os
import re
import json
import base64
import gzip
import hashlib
import mimetypes

from typing import Union

from validate_json import schema_entry_references


def datahash(data):
    return base64.b64encode(hashlib.sha1(data).digest()).decode('utf-8')


# Scripts and style sheets have their version (the ETag) in the URL: /main.js?v=<ETag>, so the HTML files always load
# the versions they were built with; the server ignores the query (server::sendResource).
# It also avoids the in-memory cache of parsed files in Firefox (SharedStyleSheetCache, the key is the URL): it is neither
# updated by the fetch() calls of /invalidate_cache nor visible in the developer tools, so after an upgrade a page
# could be rendered with the old style sheet although the new one was already in the HTTP cache.
def is_versioned(filename):
    return filename.endswith(('.js', '.css'))


# The HTML files contain just src="/name.js" and href="/name.css"
def add_versions(html, versions):
    result = re.sub(rb'(src|href)="/([^"?]+\.(?:js|css))"',
        lambda m: m[1] + b'="/' + m[2] + b'?v=' + versions[m[2].decode()].encode() + b'"', html)
    missed = re.search(rb'(src|href)\s*=\s*["\']?[^"\'\s>]*\.(js|css)["\'\s>]', result)
    assert missed is None, 'Use exactly src="/name.js" or href="/name.css": ' + missed[0].decode()
    return result


def str2c(c_str):
    if isinstance(c_str, bytes):
        return ", ".join([str(c) for c in c_str])
    c_str = str(c_str)
    return ", ".join([str(ord(c)) for c in c_str])


def find_best_divide_letter(name_list):
    name_list_len = len(name_list)
    best_letter = 'k'
    best_pos = 0
    best_value = 2*name_list_len

    for i in range(min(len(name) for name in name_list)):
        letters = list(set(name[i] for name in name_list))
        for letter in letters:
            part_count = sum(1 for name in name_list if ord(name[i]) <= ord(letter))
            if abs(name_list_len - 2*part_count) < best_value:
                best_value = abs(name_list_len - 2*part_count)
                best_letter = letter
                best_pos = i

    return best_pos, best_letter


def create_name_resolver(name_list, indent=2):
    indent_s = " " * indent
    if len(name_list) == 1:
        res_str = 'resource_' + name_list[0].replace('.', '_').replace('/', '')
        return indent_s + 'return (def && (!same_str(name, '+res_str+'.name))) ? *def : ' + res_str + ';'

    pos, letter = find_best_divide_letter([name + '\0' for name in name_list])
    list1 = [name for name in name_list if len(name) == pos or ord(name[pos]) <= ord(letter)]
    list2 = [name for name in name_list if len(name) > pos and ord(name[pos]) > ord(letter)]
    result = [
        indent_s, "if (name[%d] <= %d)"%(pos, ord(letter)), " {\n",
        create_name_resolver(list1, indent+2), "\n",
        indent_s, "}\n",
        create_name_resolver(list2, indent),
    ]
    return str().join(result)


info_struct = """
#pragma once

struct Resource {
    const char* name;
    const char* mime_type;
    const char* etag;
    const unsigned char* data;
    const unsigned int size;
    const bool versioned; // the HTML files use it with the version in the URL: name?v=<etag without the quotes>
    const bool compressed; // data is gzip-compressed (sent with "Content-Encoding: gzip", never read by the C++ code)
};

// A top-level entry of config.schema.json ("name":{...}) inside resource_config_schema_json.data
struct SchemaFragment {
    unsigned short offset;
    unsigned short length;
};

// The fragments of config.schema.json needed to validate the entry `name` (the entry and the entries it refers to);
// joined as {fragment,fragment,...} they make a valid sub-schema of `size` bytes (schema_reader.h)
struct SchemaEntry {
    const char* name;
    const struct SchemaFragment* fragments;
    unsigned int count;
    unsigned int size;
};

"""

SCHEMA_FILENAME = 'config.schema.json'
schema_entries = []


# The minified schema (the same text as json.dumps() of the whole file) and the position of every top-level entry in it
def minify_schema(schema):
    members = []
    positions = {}
    offset = 1  # '{'
    for key, value in schema.items():
        member = json.dumps(key) + ':' + json.dumps(value, indent=None, separators=(',', ':'))
        if members:
            offset += 1  # ','
        positions[key] = (offset, len(member.encode('utf-8')))
        offset += len(member.encode('utf-8'))
        members.append(member)
    text = '{' + ','.join(members) + '}'
    assert text == json.dumps(schema, indent=None, separators=(',', ':'))
    assert len(text.encode('utf-8')) < 65536, 'SchemaFragment uses 16-bit offsets'
    return text, positions


def schema_fragments(schema, positions):
    result = []
    for name in schema:
        fragments = [positions[reference] for reference in schema_entry_references(schema, name)]
        size = 2 + sum(length for _, length in fragments) + max(len(fragments) - 1, 0)
        result.append((name, fragments, size))
    return result


same_str = """
int same_str(const char* a, const char* b) {
    while (*a || *b)
        if (*(a++) != *(b++)) return 0;
    return 1;
}
"""

PATH = 'resources/'
result_header = [info_struct]
result_content = ['#include "resources.h"', '']
resource_names = []
all_srcs = dict()
total_non_minified = 0
total_minified = 0
total_final = 0

operators = ['<', '>', '<=', '>=', '=', '==', '===', '\\+', '-', '\\*', ',', ':', '\\/', '\\[', '\\]', '\\/=', '\\*=', '\\+=', '-=', '\\(', '\\)', '\\{', '\\}', ';', '\\|', '\\^', '&']
minify_extensions = {'html', 'js', 'json', 'svg', 'css'}


# Files read by the C++ code (JSON documents and sprintf templates) must stay uncompressed - the device cannot decompress.
# Compressed resources get differently named symbols (<name>_gzdata, <name>_gzsize), so reading their data
# through the old names in C++ fails at compile time.
def may_compress(filename):
    return not filename.endswith('.json') and 'template' not in filename


def gzip_bytes(data):
    # mtime=0 keeps the output (and resources.cpp) identical between runs
    return gzip.compress(data, compresslevel=9, mtime=0)


# The versions depend on each other, so they are computed in this order:
# 1. scripts and styles without UTILS_FILENAME: ETag = SHA1 of the source file;
# 2. UTILS_FILENAME: ETag = SHA1 of all source files. It contains the SHA of all resources (compared with the device)
#    and the ETags from the step 3, so its URL has to change together with any other file;
# 3. the other files: ETag = SHA1 of the content, the HTML files after adding the versions from the steps 1 and 2 -
#    otherwise a changed script would not change the ETag of the page, and the browser would keep the page with the old URL.
UTILS_FILENAME = 'utils.js'
for root, dirs, files in os.walk(PATH, topdown=False):
    for filename in files:
        with open(PATH+filename, 'br') as f: all_srcs[PATH+filename] = f.read()
all_srcs_keys = list(all_srcs)
all_srcs_keys.sort()
# This script is included, because it also decides about the content of UTILS_FILENAME
with open(__file__, 'br') as f: generator_src = f.read()
whole_src = b"\n\n".join([generator_src] + [all_srcs[k] for k in all_srcs_keys])
resources_sha1 = hashlib.sha1(whole_src).hexdigest()
versions = {key[len(PATH):]: datahash(all_srcs[key]) for key in all_srcs_keys if is_versioned(key)}
versions[UTILS_FILENAME] = datahash(whole_src)
for key in all_srcs_keys:
    if key.endswith('.html'):
        all_srcs[key] = add_versions(all_srcs[key], versions)
# UTILS_FILENAME checks the browser cache of the files without the version in the URL (each cached file expires separately)
resource_etags = {'/' + key[len(PATH):]: datahash(all_srcs[key]) for key in all_srcs_keys if not is_versioned(key)}
resource_etags_json = json.dumps(resource_etags, separators=(',', ':'), sort_keys=True)
assert '\\' not in resource_etags_json and "'" not in resource_etags_json

for root, dirs, files in os.walk(PATH, topdown=False):
    for filename in files:
        content: Union[bytes,str]
        content = all_srcs[PATH+filename]
        original_content = content
        etag = '"' + (versions[filename] if is_versioned(filename) else datahash(content)) + '"'
        if filename.split('.')[-1] in minify_extensions:
            content = content.decode('utf-8')
            if filename == SCHEMA_FILENAME:
                schema = json.loads(content)
                content, positions = minify_schema(schema)
                schema_entries = schema_fragments(schema, positions)
            elif filename.endswith('.json'):
                content = json.dumps(json.loads(content), indent=None, separators=(',', ':'))
            else:
                content = re.sub('/\\*(.|\n)*?\\*/', ' ', content)
                content = re.sub('\\/\\/[^"\'\\n]*\n', ' ', content)
                content = re.sub('^[\\s]*', '', content)
                content = re.sub('[\\s]*$', '', content)
                content = re.sub('[\\s]+', ' ', content)
                # for operator in operators:
                #     no_escaped = operator if operator[0] != '\\' else operator[1:]
                #     content = re.sub('[\\s]*'+operator+'[\\s]*', no_escaped, content)
            if filename == UTILS_FILENAME:
                content = content.replace('__RESOURCES_SHA1__', resources_sha1).replace('__RESOURCE_ETAGS__', resource_etags_json)
            while len(content) < 16: content += " "
            content = content.encode('utf-8')

        while len(content) < 16: content += b"\0"
        minified_size = len(content)
        compressed = False
        if may_compress(filename):
            gz_content = gzip_bytes(content)
            if len(gz_content) < len(content):
                content = gz_content
                compressed = True
        var_name = filename.replace('.', '_')
        data_name = var_name + ('_gzdata' if compressed else '_data')
        size_name = var_name + ('_gzsize' if compressed else '_size')
        resource_names.append('resource_'+var_name)

        result_header.append('extern const unsigned char '+data_name+'[];')
        result_header.append('extern const char '+var_name+'_filename[];')
        result_header.append('extern const char '+var_name+'_mime_type[];')
        result_header.append('extern const char '+var_name+'_etag[];')
        result_header.append('extern const unsigned int '+size_name+';')
        result_header.append('extern const struct Resource resource_'+var_name+';')
        result_header.append('')

        result_content.append('const unsigned char '+data_name+'[] = {'+str2c(content+b"\0")+'};')
        result_content.append('const char '+var_name+'_filename[] = {'+str2c('/'+filename+"\0")+'};')
        result_content.append('const char '+var_name+'_mime_type[] = {'+str2c(str(mimetypes.guess_type(PATH+filename)[0])+"\0")+'};')
        result_content.append('const char '+var_name+'_etag[] = {'+str2c(etag+"\0")+'};')
        result_content.append('const unsigned int '+size_name+' = '+str(len(content))+';')
        result_content.append('const struct Resource resource_'+var_name+' = {')
        result_content.append(' .name = '+var_name+'_filename,')
        result_content.append(' .mime_type = '+var_name+'_mime_type,')
        result_content.append(' .etag = '+var_name+'_etag,')
        result_content.append(' .data = '+data_name+',')
        result_content.append(' .size = '+size_name+',')
        result_content.append(' .versioned = '+('true' if is_versioned(filename) else 'false')+',')
        result_content.append(' .compressed = '+('true' if compressed else 'false')+',')
        result_content.append('};')
        result_content.append('')

        total_non_minified += len(original_content)
        total_minified += minified_size
        total_final += len(content)
        print(filename, len(original_content), minified_size, len(content), 'gzip' if compressed else '')


print("Total original:", total_non_minified)
print("Total minified:", total_minified)
print("Total final (minified + gzip):", total_final)
print("Compression rate: %.4f"%(total_final/total_non_minified))

assert schema_entries, SCHEMA_FILENAME + ' not found'
result_header.append('extern const struct SchemaEntry schema_entries[];')
result_header.append('extern const unsigned int schema_entries_count;')
result_header.append('')
for i, (name, fragments, size) in enumerate(schema_entries):
    result_content.append('static const struct SchemaFragment schema_fragments_%d[] = {%s};' % (i, ', '.join('{%d, %d}' % fragment for fragment in fragments)))
result_content.append('const struct SchemaEntry schema_entries[] = {')
for i, (name, fragments, size) in enumerate(schema_entries):
    result_content.append(' {%s, schema_fragments_%d, %d, %d},' % (json.dumps(name), i, len(fragments), size))
result_content.append('};')
result_content.append('const unsigned int schema_entries_count = %d;' % len(schema_entries))
result_content.append('')

result_header.append('extern const struct Resource* resources[];')
result_header.append('extern const unsigned int resources_count;')
result_header.append('')
result_header.append('extern const char* RESOURCES_SHA1;')
result_header.append('')
result_header.append('const struct Resource& getResourceByName(const char* name, const struct Resource* def=0);')
result_header.append('')

result_content.append('const struct Resource* resources[] = {'+','.join(['&'+name for name in resource_names])+'};')
result_content.append('const unsigned int resources_count = '+str(len(resource_names))+';')
result_content.append('')
result_content.append(same_str)
result_content.append('')
result_content.append('const char* RESOURCES_SHA1 = "'+resources_sha1+'";')
result_content.append('')
result_content.append('const struct Resource& getResourceByName(const char* name, const struct Resource* def) {')
result_content.append(create_name_resolver([rs[len('resources'):] for rs in all_srcs.keys()]))
result_content.append('}')
result_content.append('')

with open('main/src/resources.h', 'w') as fw: fw.write("\n".join(result_header))
with open('main/src/resources.cpp', 'w') as fw: fw.write("\n".join(result_content))
