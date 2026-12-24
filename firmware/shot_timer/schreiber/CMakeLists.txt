# Schreibt den Shot-Timer über CN3 in den MC9S08PA16A. Läuft auf dem ESP32-C3 SuperMini, bauen und benutzen: ./schreiben.sh
cmake_minimum_required(VERSION 3.16)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
set(COMPONENTS main)
project(shot_timer_schreiber)
