---
name: meojson
description: Use when working with MaaFramework C++ code that directly uses meojson types or parsing, MEO_* macros, or json::ext::jsonization. For Pipeline JSON only or logging only, use the protocol docs or maa-logging instead.
---

# meojson in MaaFramework

Use `<meojson/json.hpp>` from `source/MaaUtils/include/meojson/`. See [reference.md](reference.md) for constructors, lookups, iteration, and detailed API examples.

## Parsing and access

- Check the `std::optional` from `json::parse`, `json::parsec` (JSONC), or `json::open`, then check the expected root type (for example, `is_object()`) before calling `as_object()`. Direct `as_*()` access throws on type mismatch.
- When an absent field may take a default but the wrong type is an error, use typed `find<T>()` plus `exists()`. Do not silently default an invalid field. Follow `get_and_check_value` in [PipelineParser.cpp](../../../source/MaaFramework/Resource/PipelineParser.cpp).
- In an object merge (`left | right` or `left |= right`), the right-hand value wins on key conflicts. `|=` changes the left operand in place.

## Struct conversion

`MEO_JSONIZATION` generates all three methods: `to_json()`, `from_json()`, and `check_json()`. Use `MEO_TOJSON` for dump-only structs, as in [PipelineTypesV2.h](../../../source/MaaFramework/Resource/PipelineTypesV2.h). Use `MEO_FROMJSON` or `MEO_CHECKJSON` when only that method is needed.

Fields are required by default. `MEO_OPT` applies to just the next field and preserves its default when the key is absent. When renaming an optional key, put `MEO_OPT` before `MEO_KEY`:

```cpp
struct Config {
    std::string name;
    int timeout_ms = 5000;

    MEO_JSONIZATION(name, MEO_OPT MEO_KEY("timeout") timeout_ms);
};
```

## Custom types and logging

Use a `json::ext::jsonization<T>` specialization for types needing custom conversion. `source/MaaUtils/include/MaaUtils/JsonExt.hpp` defines the framework's conversions (including UTF-8 strings and paths, and OpenCV types); see [the specialization table and example](reference.md#maaframework-extjsonization-specializations). Dump-only conversions do not provide parsing.

`operator<<` is a fallback in MaaUtils `LogStream`, not a JSON conversion. For log output, see [maa-logging](../maa-logging/SKILL.md).
