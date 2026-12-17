#!/bin/bash

find src -type f -name "*.cpp" ! -name 'NetworkInfo.cpp' -o -name "*.h" -exec clang-format -style="{ BasedOnStyle: Microsoft, ColumnLimit: 256, IndentWidth: 2, TabWidth: 2, UseTab: Never }" --sort-includes -i {} \;

