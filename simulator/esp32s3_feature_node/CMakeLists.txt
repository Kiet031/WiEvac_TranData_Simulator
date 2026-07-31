cmake_minimum_required(VERSION 3.16)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(wievac_feature_simulator)

if(NOT IDF_TARGET STREQUAL "esp32s3")
    message(FATAL_ERROR
        "WiEvac simulator supports ESP32-S3 only. Run: idf.py set-target esp32s3")
endif()
