# SPDX-License-Identifier: MIT
cmake_minimum_required(VERSION 3.16)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)

# 앱 버전 문자열(부팅/About). 배포판은 stable.
set(PROJECT_VER "2.0.0")
project(miniradio-v2 VERSION 2.0.0)
