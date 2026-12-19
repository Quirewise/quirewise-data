# Quirewise Data

Structured-data provider for Quirewise: JSON, JSONL, YAML, TOML, VCF, XML, OPML and IPYNB.

CMake target: `Quirewise::Data`
Public provider header: `quirewise/data/data.h`
Public XML tree API: `quirewise/data/xml.h`

## Build

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release `
  -DQUIREWISE_CORE_SOURCE_DIR=../quirewise-core `
  -DQUIREWISE_BASE_SOURCE_DIR=../quirewise-base
cmake --build build
ctest --test-dir build --output-on-failure
```

Part of the Quirewise 15-package source tree. See the workspace README for the full build and release instructions.
