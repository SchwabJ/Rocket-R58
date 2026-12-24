# Probe der Trägerplatine Z1, siehe ../LIESMICH.md. Bauen: ../aufspielen.sh
cmake_minimum_required(VERSION 3.16)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
set(COMPONENTS main)
project(z1_probe)
