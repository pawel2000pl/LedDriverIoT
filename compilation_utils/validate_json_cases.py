import copy
import json
import math
import os
import sys

# Runs the test cases (compilation_utils/validate_json_cases.json) through compilation_utils/validate_json.py
# and compares the results with the output of validate_json_cases.cpp (the C++ validator of the device).
# run from main project directory:
# python3 compilation_utils/validate_json_cases.py cpp_results.jsonl

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from validate_json import validate_json, json_member  # noqa: E402


def read_json(filename):
    with open(filename, encoding="utf-8") as file:
        return json.load(file)


# ArduinoJson and Python print floats with different numbers of digits
def same_json(a, b):
    if isinstance(a, bool) or isinstance(b, bool):
        return a is b
    if isinstance(a, (int, float)) and isinstance(b, (int, float)):
        return a == b or math.isclose(a, b, rel_tol=1e-5)
    if isinstance(a, list) and isinstance(b, list):
        return len(a) == len(b) and all(same_json(x, y) for x, y in zip(a, b))
    if isinstance(a, dict) and isinstance(b, dict):
        return a.keys() == b.keys() and all(same_json(a[key], b[key]) for key in a)
    return a == b


if __name__ == "__main__":
    if len(sys.argv) != 2:
        print("Usage: python3 compilation_utils/validate_json_cases.py <output of validate_json_cases.cpp>")
        sys.exit(2)

    schema = read_json("resources/config.schema.json")
    cases = read_json("compilation_utils/validate_json_cases.json")
    with open(sys.argv[1], encoding="utf-8") as file:
        cpp_results = [json.loads(line) for line in file if line.strip()]
    if len(cpp_results) != len(cases):
        print(f"Different numbers of results: C++ {len(cpp_results)}, test cases {len(cases)}")
        sys.exit(1)

    failed = 0
    for i, (case, cpp) in enumerate(zip(cases, cpp_results)):
        data = copy.deepcopy(case.get("data"))
        defaults = read_json(case["default_file"]) if "default_file" in case else case.get("default")
        message = validate_json(data, schema, json_member(schema, case["type"]), ".", defaults)
        if message != cpp["message"] or not same_json(data, cpp["data"]):
            failed += 1
            note = (", " + case["note"]) if "note" in case else ""
            print(f"Case {i} ({case['type']}{note}): {json.dumps(case.get('data'))[:200]}")
            print(f"    C++:    {json.dumps(cpp['message'])}" + ("" if same_json(data, cpp["data"]) else " data: " + json.dumps(cpp["data"])[:200]))
            print(f"    Python: {json.dumps(message)}" + ("" if same_json(data, cpp["data"]) else " data: " + json.dumps(data)[:200]))
    print(f"{len(cases) - failed} of {len(cases)} cases give the same result in C++ and Python")
    sys.exit(1 if failed else 0)
