"use strict";

/* Runs the test cases (compilation_utils/validate_json_cases.json) through resources/validate_json.js
   and compares the results with the output of validate_json_cases.cpp (the C++ validator of the device).
   run from main project directory:
   node compilation_utils/validate_json_cases.js cpp_results.jsonl */

const fs = require('fs');
const {validateJson} = require('../resources/validate_json.js');

function readJson(filename) {
    return JSON.parse(fs.readFileSync(filename, 'utf8'));
}

/* ArduinoJson and JavaScript print floats with different numbers of digits */
function sameJson(a, b) {
    if (typeof a === 'number' && typeof b === 'number')
        return a === b || Math.abs(a - b) <= 1e-5 * Math.max(Math.abs(a), Math.abs(b));
    if (Array.isArray(a) || Array.isArray(b)) {
        if (!Array.isArray(a) || !Array.isArray(b) || a.length !== b.length) return false;
        return a.every((value, i)=>sameJson(value, b[i]));
    }
    if (typeof a === 'object' && typeof b === 'object' && a !== null && b !== null) {
        const keys = Object.keys(a);
        if (keys.length !== Object.keys(b).length) return false;
        return keys.every((key)=>Object.prototype.hasOwnProperty.call(b, key) && sameJson(a[key], b[key]));
    }
    return a === b;
}

if (process.argv.length !== 3) {
    console.log('Usage: node compilation_utils/validate_json_cases.js <output of validate_json_cases.cpp>');
    process.exit(2);
}

const schema = readJson('resources/config.schema.json');
const cases = readJson('compilation_utils/validate_json_cases.json');
const cppResults = fs.readFileSync(process.argv[2], 'utf8').split('\n').filter((line)=>line.trim() !== '').map((line)=>JSON.parse(line));
if (cppResults.length !== cases.length) {
    console.log('Different numbers of results: C++ ' + cppResults.length + ', test cases ' + cases.length);
    process.exit(1);
}

let failed = 0;
let knownDifferences = 0;
cases.forEach((testCase, i)=>{
    const data = testCase.data === undefined ? null : JSON.parse(JSON.stringify(testCase.data));
    const defaults = testCase.default_file ? readJson(testCase.default_file) : (testCase.default ?? null);
    const message = validateJson(data, schema, schema[testCase.type] ?? null, '.', defaults);
    const cpp = cppResults[i];
    if (message !== cpp.message || !sameJson(data, cpp.data)) {
        /* documented differences (js_differs: the reason) */
        if (testCase.js_differs) {
            knownDifferences++;
            return;
        }
        failed++;
        console.log('Case ' + i + ' (' + testCase.type + (testCase.note ? ', ' + testCase.note : '') + '): ' + JSON.stringify(testCase.data).substring(0, 200));
        console.log('    C++: ' + JSON.stringify(cpp.message) + (sameJson(data, cpp.data) ? '' : ' data: ' + JSON.stringify(cpp.data).substring(0, 200)));
        console.log('    JS:  ' + JSON.stringify(message) + (sameJson(data, cpp.data) ? '' : ' data: ' + JSON.stringify(data).substring(0, 200)));
    }
});
console.log((cases.length - failed - knownDifferences) + ' of ' + cases.length + ' cases give the same result in C++ and JS'
    + (knownDifferences ? ' (+ ' + knownDifferences + ' known differences)' : ''));
process.exit(failed ? 1 : 0);
