"use strict";

/* Translated from main/validate_json.cpp with Claude */

/* Client-side copy of the device validator (main/src/validate_json.cpp; another copy: compilation_utils/validate_json.py).
   A change in the validation semantics must be made in all copies (compilation_utils/validate_json_cases.json
   compares this file with the C++ code, see quick_check.sh).
   JavaScript differs from ArduinoJson and regcomp()/regexec(); compensated here, so that the result is the same as on the device:
   - strings are checked as UTF-8 bytes (lengths and regular expressions),
   - regular expressions are POSIX extended - bracket expressions are converted to the JavaScript syntax,
     a dot matches a new line too, the text ends at the first zero byte,
   - ranges are checked with the value rounded to float (object.as<float>()),
   - an integer has to fit in int32 (object.is<int>()),
   - a key with the null value counts as missing (object[key].isNull()).
   JSON.parse() does not keep 5.0 apart from 5, so 5.0 passes as an integer here (the device rejects such a text),
   but the data validated here is sent with JSON.stringify(), which writes it as 5 - so the device accepts it too. */


const JSON_SIMPLE_TYPES = ['object', 'array', 'boolean', 'int', 'integer', 'float', 'bool', 'string'];
const JSON_INT_MIN = -2147483648;
const JSON_INT_MAX = 2147483647;
const JSON_SCHEMA_URL = '/config.schema.json';


function jsonIsObject(value) {
    return typeof value === 'object' && value !== null && !Array.isArray(value);
}


function jsonIsNull(value) {
    return value === null || value === undefined;
}


/* object[key] of ArduinoJson: null for a missing key or when the value is not an object */
function jsonMember(object, key) {
    if (!jsonIsObject(object) || !Object.prototype.hasOwnProperty.call(object, key))
        return null;
    return object[key];
}


/* array[index] of ArduinoJson: null outside of the array or when the value is not an array */
function jsonElement(array, index) {
    if (!Array.isArray(array) || index < 0 || index >= array.length)
        return null;
    return array[index];
}


/* size() of ArduinoJson: the number of elements of an array or an object, otherwise 0 */
function jsonSize(value) {
    if (Array.isArray(value))
        return value.length;
    if (jsonIsObject(value))
        return Object.keys(value).length;
    return 0;
}


function jsonIsInt(value) {
    return Number.isInteger(value) && value >= JSON_INT_MIN && value <= JSON_INT_MAX;
}


function jsonIsFloat(value) {
    return typeof value === 'number';
}


/* A deep copy, the same as sending the value as JSON (assignment of a JsonVariant copies the value) */
function jsonCopy(value) {
    if (value === undefined)
        return null;
    return JSON.parse(JSON.stringify(value));
}


/* The text as the C++ code sees it: one character per UTF-8 byte */
function jsonByteString(text) {
    let result = '';
    for (const byte of new TextEncoder().encode(text))
        result += String.fromCharCode(byte);
    return result;
}


const POSIX_CHARACTER_CLASSES = {
    alnum: '0-9A-Za-z',
    alpha: 'A-Za-z',
    blank: ' \\t',
    cntrl: '\\x00-\\x1f\\x7f',
    digit: '0-9',
    graph: '!-~',
    lower: 'a-z',
    print: ' -~',
    punct: '!-\\/:-@\\[-`{-~',
    space: ' \\t\\n\\v\\f\\r',
    upper: 'A-Z',
    xdigit: '0-9A-Fa-f'
};


/* POSIX extended regular expression (regcomp with REG_EXTENDED) -> source of a JavaScript RegExp.
   The syntax differs mostly in bracket expressions: "]" right after "[" or "[^" is a literal character,
   a backslash is a literal character and [:name:] is a character class. Throws on unsupported syntax. */
function posixToJsRegExpSource(pattern) {
    let result = '';
    let i = 0;
    while (i < pattern.length) {
        const c = pattern[i];
        if (c === '\\') {
            if (i + 1 >= pattern.length)
                throw new SyntaxError('Trailing backslash');
            const next = pattern[i + 1];
            /* an escaped letter or digit is that character (no \d, \w, ... in POSIX) */
            result += /[0-9A-Za-z]/.test(next) ? next : '\\' + next;
            i += 2;
            continue;
        }
        if (c !== '[') {
            result += c;
            i++;
            continue;
        }
        i++;
        let set = '';
        if (pattern[i] === '^') {
            set = '^';
            i++;
        }
        const start = i;
        for (;;) {
            if (i >= pattern.length)
                throw new SyntaxError('Unterminated bracket expression');
            const d = pattern[i];
            if (d === ']' && i > start) {
                i++;
                break;
            }
            if (d === '[' && pattern[i + 1] === ':') {
                const end = pattern.indexOf(':]', i + 2);
                const name = end < 0 ? '' : pattern.substring(i + 2, end);
                if (!Object.prototype.hasOwnProperty.call(POSIX_CHARACTER_CLASSES, name))
                    throw new SyntaxError('Unknown character class');
                set += POSIX_CHARACTER_CLASSES[name];
                i = end + 2;
                continue;
            }
            if (d === '[' && (pattern[i + 1] === '.' || pattern[i + 1] === '='))
                throw new SyntaxError('Collating elements are not supported');
            if (d === '-' && i > start && pattern[i + 1] !== ']') {
                /* a range */
                set += '-';
                i++;
                continue;
            }
            set += '\\]^-['.includes(d) ? '\\' + d : d;
            i++;
        }
        result += '[' + set + ']';
    }
    return result;
}


const jsonRegExpCache = new Map();


/* null when the pattern is invalid */
function compilePosixRegExp(pattern) {
    if (!jsonRegExpCache.has(pattern)) {
        let compiled = null;
        try {
            compiled = new RegExp(posixToJsRegExpSource(jsonByteString(pattern)), 's');
        } catch {
            compiled = null;
        }
        jsonRegExpCache.set(pattern, compiled);
    }
    return jsonRegExpCache.get(pattern);
}


function validateRange(object, schema) {
    const value = Math.fround(object);
    const minValue = jsonMember(schema, 'min_value');
    const maxValue = jsonMember(schema, 'max_value');
    if (jsonIsFloat(minValue) && value < minValue) return false;
    if (jsonIsFloat(maxValue) && value > maxValue) return false;
    return true;
}


/* Returns '' when the object is valid, otherwise the error message (the same as on the device).
   Missing keys and array items are filled in the object from the defaults (if given). */
function validateJson(object, schema, objectType, path='.', defaults=null) {

    const objectTypeIsInline = typeof objectType === 'string';

    if (objectTypeIsInline && !JSON_SIMPLE_TYPES.includes(objectType))
        return validateJson(object, schema, jsonMember(schema, objectType), path, defaults);

    const objectSchema = objectTypeIsInline ? {} : objectType;
    const schemaType = jsonMember(objectSchema, 'type');
    const type = objectTypeIsInline ? objectType : typeof schemaType === 'string' ? schemaType : 'object';

    if (type === 'object') {
        if (!jsonIsObject(object)) return 'Invalid type: ' + path + ' expected: object';
        const fields = schemaType === 'object' ? jsonMember(objectSchema, 'fields') : objectSchema;
        for (const [key, fieldType] of Object.entries(jsonIsObject(fields) ? fields : {})) {
            if (jsonIsNull(jsonMember(object, key))) {
                if (jsonIsNull(defaults))
                    return 'Missing key: ' + path + '/' + key;
                object[key] = jsonCopy(jsonMember(defaults, key));
            }
            const result = validateJson(object[key], schema, fieldType, path + '/' + key, jsonMember(defaults, key));
            if (result.length !== 0) return result;
        }
    }

    if (type === 'array') {
        if (!Array.isArray(object)) return 'Invalid type: ' + path + ' expected: array';
        const item = jsonMember(objectSchema, 'item');
        const maxLength = jsonMember(objectSchema, 'max_length');
        const minLength = jsonMember(objectSchema, 'min_length');
        const length = jsonMember(objectSchema, 'length');
        let size = object.length;
        const defaultsSize = jsonSize(defaults);
        if (!jsonIsNull(defaults) && size < defaultsSize && (jsonIsInt(minLength) || jsonIsInt(length))) {
            for (let i = size; i < defaultsSize; i++)
                object.push(jsonCopy(jsonElement(defaults, i)));
            size = defaultsSize;
        }
        if (jsonIsInt(maxLength) && size > maxLength) return 'Array too long: ' + path;
        if (jsonIsInt(minLength) && size < minLength) return 'Array too short: ' + path;
        if (jsonIsInt(length) && size !== length) return 'Invalid array size: ' + path;
        for (let i = 0; i < size; i++) {
            const result = validateJson(object[i], schema, item, path + '/' + i, jsonElement(defaults, i < defaultsSize ? i : defaultsSize - 1));
            if (result.length !== 0) return result;
        }
    }

    if (type === 'float') {
        if (!jsonIsFloat(object)) return 'Invalid type: ' + path + ' expected: float';
        if (!validateRange(object, objectSchema)) return 'Invalid range: ' + path;
    }
    if (type === 'integer') {
        if (!jsonIsInt(object)) return 'Invalid type: ' + path + ' expected: integer';
        if (!validateRange(object, objectSchema)) return 'Invalid range: ' + path;
    }
    if (type === 'bool' || type === 'boolean') {
        if (typeof object !== 'boolean') return 'Invalid type: ' + path + ' expected: boolean';
    }
    if (type === 'string' || type === 'text') {
        if (typeof object !== 'string') return 'Invalid type: ' + path + ' expected: string';
        const bytes = jsonByteString(object);
        const maxLength = jsonMember(objectSchema, 'max_length');
        const minLength = jsonMember(objectSchema, 'min_length');
        if (jsonIsInt(maxLength) && bytes.length > maxLength) return 'Text too long: ' + path;
        if (jsonIsInt(minLength) && bytes.length < minLength) return 'Text too short: ' + path;
        const regexp = jsonMember(objectSchema, 'regexp');
        const regex = jsonMember(objectSchema, 'regex');
        if (typeof regexp === 'string' || typeof regex === 'string') {
            const compiled = compilePosixRegExp(typeof regexp === 'string' ? regexp : regex);
            if (compiled === null)
                return 'Invalid regular expression in the schema of entry: ' + path;
            if (!compiled.test(bytes.split('\0')[0]))
                return 'Text does not match the required pattern: ' + path;
        }
    }

    return '';
}


const jsonResourceCache = new Map();


/* Downloaded once per page; a failed download is forgotten, so the next call tries again */
function loadJsonResource(url) {
    if (!jsonResourceCache.has(url)) {
        const promise = fetch(url).then((response)=>{
            if (!response.ok)
                throw new Error('Cannot load ' + url + ' (HTTP ' + response.status + ')');
            return response.json();
        });
        promise.catch(()=>{
            if (jsonResourceCache.get(url) === promise)
                jsonResourceCache.delete(url);
        });
        jsonResourceCache.set(url, promise);
    }
    return jsonResourceCache.get(url);
}


function loadJsonSchema() {
    return loadJsonResource(JSON_SCHEMA_URL);
}


/* Pages that validate JSON download the schema in advance: right after the requests needed to show the page
   (the device handles the requests one by one - the schema must not delay the data shown on the page).
   assertJson() waits for this download (the same promise) or starts it again after an error.
   Returns a promise that resolves (never rejects) when the download has finished. */
function prefetchJsonSchema(after=null) {
    return Promise.resolve(after).catch(()=>null).then(()=>loadJsonSchema()).then(()=>true, ()=>false);
}


/* Validates a copy of the data against the schema entry schemaName (formerly POST /assert_json on the device).
   defaultData: an object or the URL of a JSON file with the defaults for missing keys.
   Returns {status: 'ok', data: the copy with the defaults filled in} or {status: 'error', message: ...}.
   Throws when the schema (or the defaults) cannot be downloaded. */
async function assertJson(data, schemaName, defaultData=null) {
    const schema = await loadJsonSchema();
    if (typeof defaultData === 'string' || defaultData instanceof String)
        defaultData = await loadJsonResource(String(defaultData));
    const copy = jsonCopy(data);
    const message = validateJson(copy, schema, jsonMember(schema, schemaName), '.', defaultData);
    if (message.length !== 0)
        return {status: 'error', message: message};
    return {status: 'ok', data: copy};
}


/* For the host-side checks (node) */
if (typeof module !== 'undefined' && module.exports)
    module.exports = {validateJson, posixToJsRegExpSource};
