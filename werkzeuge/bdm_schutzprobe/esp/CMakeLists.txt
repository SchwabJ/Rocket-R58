# BDM-Schutzprobe für den ESP32-C3 SuperMini, siehe ../LIESMICH.md. Bauen: . ~/esp/esp-idf/export.sh && idf.py build
cmake_minimum_required(VERSION 3.16)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
set(COMPONENTS main)
project(bdm_schutzprobe)
