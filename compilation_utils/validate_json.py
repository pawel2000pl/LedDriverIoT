import copy
import json
import math
import re
import struct
from sys import argv

# Translated from main/validate_json.cpp with Claude

# Host-side copy of the device validator (main/src/validate_json.cpp; another copy: resources/validate_json.js).
# A change in the validation semantics must be made in all copies (compilation_utils/validate_json_cases.json
# compares the copies with the C++ code, see quick_check.sh).
# Python differs from ArduinoJson and regcomp()/regexec(); compensated here, so that the result is the same as on the device:
# - strings are checked as UTF-8 bytes (lengths and regular expressions),
# - regular expressions are POSIX extended - converted to the Python syntax (bracket expressions, "$", escapes),
#   a dot matches a new line too, the text ends at the first zero byte,
# - ranges are checked with the value rounded to float (object.as<float>()),
# - an integer has to fit in int32 (object.is<int>()), a bool is not a number,
# - a key with the null value counts as missing (object[key].isNull()).

JSON_SIMPLE_TYPES = ["object", "array", "boolean", "int", "integer", "float", "bool", "string"]
JSON_INT_MIN = -2147483648
JSON_INT_MAX = 2147483647


def json_is_object(value):
    return isinstance(value, dict)


# object[key] of ArduinoJson: None for a missing key or when the value is not an object
def json_member(obj, key):
    if not isinstance(obj, dict):
        return None
    return obj.get(key)


# array[index] of ArduinoJson: None outside of the array or when the value is not an array
def json_element(array, index):
    if not isinstance(array, list) or index < 0 or index >= len(array):
        return None
    return array[index]


# size() of ArduinoJson: the number of elements of an array or an object, otherwise 0
def json_size(value):
    if isinstance(value, (list, dict)):
        return len(value)
    return 0


def json_is_int(value):
    return isinstance(value, int) and not isinstance(value, bool) and JSON_INT_MIN <= value <= JSON_INT_MAX


def json_is_float(value):
    return isinstance(value, (int, float)) and not isinstance(value, bool)


def json_is_string(value):
    return isinstance(value, str)


# The text as the C++ code sees it: one character per UTF-8 byte
def json_byte_string(text):
    return text.encode("utf-8", "surrogatepass").decode("latin-1")


# object.as<float>()
def to_float32(value):
    try:
        return struct.unpack("f", struct.pack("f", value))[0]
    except OverflowError:
        return math.copysign(math.inf, value)


POSIX_CHARACTER_CLASSES = {
    "alnum": "0-9A-Za-z",
    "alpha": "A-Za-z",
    "blank": " \\t",
    "cntrl": "\\x00-\\x1f\\x7f",
    "digit": "0-9",
    "graph": "!-~",
    "lower": "a-z",
    "print": " -~",
    "punct": "!-\\/:-@\\[-`{-~",
    "space": " \\t\\n\\v\\f\\r",
    "upper": "A-Z",
    "xdigit": "0-9A-Fa-f",
}


# POSIX extended regular expression (regcomp with REG_EXTENDED) -> Python regular expression.
# In bracket expressions "]" right after "[" or "[^" is a literal character, a backslash is a literal character
# and [:name:] is a character class. "$" is the end of the text (in Python also before a final new line).
# Raises ValueError on unsupported syntax.
def posix_to_python_regexp(pattern):
    result = ""
    i = 0
    while i < len(pattern):
        c = pattern[i]
        if c == "\\":
            if i + 1 >= len(pattern):
                raise ValueError("Trailing backslash")
            following = pattern[i + 1]
            # an escaped letter or digit is that character (no \d, \w, ... in POSIX)
            result += following if following.isascii() and following.isalnum() else re.escape(following)
            i += 2
            continue
        if c == "$":
            result += "\\Z"
            i += 1
            continue
        if c != "[":
            result += c
            i += 1
            continue
        i += 1
        members = ""
        if i < len(pattern) and pattern[i] == "^":
            members = "^"
            i += 1
        start = i
        while True:
            if i >= len(pattern):
                raise ValueError("Unterminated bracket expression")
            d = pattern[i]
            if d == "]" and i > start:
                i += 1
                break
            if d == "[" and pattern[i + 1:i + 2] == ":":
                end = pattern.find(":]", i + 2)
                name = pattern[i + 2:end] if end >= 0 else ""
                if name not in POSIX_CHARACTER_CLASSES:
                    raise ValueError("Unknown character class")
                members += POSIX_CHARACTER_CLASSES[name]
                i = end + 2
                continue
            if d == "[" and pattern[i + 1:i + 2] in (".", "="):
                raise ValueError("Collating elements are not supported")
            if d == "-" and i > start and pattern[i + 1:i + 2] != "]":
                # a range
                members += "-"
                i += 1
                continue
            # escaped also the characters of the possible future set operations of Python (&&, ||, ~~, --)
            members += "\\" + d if d in "\\]^-[&|~" else d
            i += 1
        result += "[" + members + "]"
    return result


_regexp_cache = {}


# None when the pattern is invalid
def compile_posix_regexp(pattern):
    if pattern not in _regexp_cache:
        try:
            compiled = re.compile(posix_to_python_regexp(json_byte_string(pattern)), re.DOTALL)
        except (ValueError, re.error):
            compiled = None
        _regexp_cache[pattern] = compiled
    return _regexp_cache[pattern]


def validate_range(value, schema):
    value = to_float32(value)
    min_value = json_member(schema, "min_value")
    max_value = json_member(schema, "max_value")
    if json_is_float(min_value) and value < min_value:
        return False
    if json_is_float(max_value) and value > max_value:
        return False
    return True


# Returns "" when the object is valid, otherwise the error message (the same as on the device).
# Missing keys and array items are filled in the object from the defaults (if given).
def validate_json(obj, schema, object_type, path=".", defaults=None):

    object_type_is_inline = isinstance(object_type, str)

    if object_type_is_inline and object_type not in JSON_SIMPLE_TYPES:
        return validate_json(obj, schema, json_member(schema, object_type), path, defaults)

    object_schema = {} if object_type_is_inline else object_type
    schema_type = json_member(object_schema, "type")
    type_name = object_type if object_type_is_inline else schema_type if isinstance(schema_type, str) else "object"

    if type_name == "object":
        if not json_is_object(obj):
            return f"Invalid type: {path} expected: object"
        fields = json_member(object_schema, "fields") if schema_type == "object" else object_schema
        for key, field_type in (fields.items() if json_is_object(fields) else []):
            if obj.get(key) is None:
                if defaults is None:
                    return f"Missing key: {path}/{key}"
                obj[key] = copy.deepcopy(json_member(defaults, key))
            result = validate_json(obj[key], schema, field_type, f"{path}/{key}", json_member(defaults, key))
            if result:
                return result

    if type_name == "array":
        if not isinstance(obj, list):
            return f"Invalid type: {path} expected: array"
        item = json_member(object_schema, "item")
        max_length = json_member(object_schema, "max_length")
        min_length = json_member(object_schema, "min_length")
        length = json_member(object_schema, "length")
        size = len(obj)
        defaults_size = json_size(defaults)
        if defaults is not None and size < defaults_size and (json_is_int(min_length) or json_is_int(length)):
            for i in range(size, defaults_size):
                obj.append(copy.deepcopy(json_element(defaults, i)))
            size = defaults_size
        if json_is_int(max_length) and size > max_length:
            return f"Array too long: {path}"
        if json_is_int(min_length) and size < min_length:
            return f"Array too short: {path}"
        if json_is_int(length) and size != length:
            return f"Invalid array size: {path}"
        for i in range(size):
            result = validate_json(obj[i], schema, item, f"{path}/{i}", json_element(defaults, i if i < defaults_size else defaults_size - 1))
            if result:
                return result

    if type_name == "float":
        if not json_is_float(obj):
            return f"Invalid type: {path} expected: float"
        if not validate_range(obj, object_schema):
            return f"Invalid range: {path}"

    if type_name == "integer":
        if not json_is_int(obj):
            return f"Invalid type: {path} expected: integer"
        if not validate_range(obj, object_schema):
            return f"Invalid range: {path}"

    if type_name in ("bool", "boolean"):
        if not isinstance(obj, bool):
            return f"Invalid type: {path} expected: boolean"

    if type_name in ("string", "text"):
        if not json_is_string(obj):
            return f"Invalid type: {path} expected: string"
        text = json_byte_string(obj)
        max_length = json_member(object_schema, "max_length")
        min_length = json_member(object_schema, "min_length")
        if json_is_int(max_length) and len(text) > max_length:
            return f"Text too long: {path}"
        if json_is_int(min_length) and len(text) < min_length:
            return f"Text too short: {path}"
        regexp = json_member(object_schema, "regexp")
        regex = json_member(object_schema, "regex")
        if isinstance(regexp, str) or isinstance(regex, str):
            compiled = compile_posix_regexp(regexp if isinstance(regexp, str) else regex)
            if compiled is None:
                return f"Invalid regular expression in the schema of entry: {path}"
            # regexec() gets a C string - it ends at the first zero byte
            if not compiled.search(text.split("\0")[0]):
                return f"Text does not match the required pattern: {path}"

    return ""


# Names of the top-level schema entries needed to validate the entry `name` (itself included), in the order of the schema.
# The references are followed the same way as validate_json() resolves them. Used by compile_resources.py.
def schema_entry_references(schema, name):
    found = set()

    def visit(object_type):
        if isinstance(object_type, str):
            if object_type in JSON_SIMPLE_TYPES or object_type in found or object_type not in schema:
                return
            found.add(object_type)
            visit(schema[object_type])
            return
        if not isinstance(object_type, dict):
            return
        schema_type = object_type.get("type")
        type_name = schema_type if isinstance(schema_type, str) else "object"
        if type_name == "object":
            fields = object_type.get("fields") if schema_type == "object" else object_type
            if isinstance(fields, dict):
                for field_type in fields.values():
                    visit(field_type)
        elif type_name == "array":
            visit(object_type.get("item"))

    visit(name)
    return [key for key in schema if key in found]


if __name__ == "__main__":

    if len(argv) not in {3, 4}:
        print("Usage:\n\tvalidate_json.py <object_filename.json> <schema_filename.json> [type]")
        exit(1)

    with open(argv[1], encoding="utf-8") as file:
        obj = json.load(file)
    with open(argv[2], encoding="utf-8") as file:
        schema = json.load(file)
    name = "main" if len(argv) == 3 else argv[3]

    result = validate_json(obj, schema, json_member(schema, name))
    if result:
        print(f"Validation failed: {result}")
        exit(1)
    else:
        print("Validation passed")
        exit(0)
