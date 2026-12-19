cmake_minimum_required(VERSION 3.20)
project(DiskBridgeNative VERSION 0.4.0 LANGUAGES CXX)
include(CTest)
add_subdirectory(native)

option(DISKBRIDGE_NTFS_LOCAL_LAB "Build the unprivileged macOS NTFS image lab" OFF)
if(DISKBRIDGE_NTFS_LOCAL_LAB)
  add_subdirectory(lab/ntfs_local)
endif()
