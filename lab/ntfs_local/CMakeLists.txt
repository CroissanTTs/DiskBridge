# SPDX-License-Identifier: MIT
if(NOT APPLE)
  message(FATAL_ERROR "The local image lab uses macOS facilities")
endif()

add_executable(ntfs_local_service private.cpp)
target_link_libraries(ntfs_local_service PRIVATE bridgefs)
target_compile_options(ntfs_local_service PRIVATE -Wall -Wextra -Wpedantic -Werror)

# CTest does not mount anything or request access to protected folders.
if(BUILD_TESTING)
  # Test the production engine directly. Only the packing experiment needs a
  # separate library and zlib.
  add_test(NAME local_origin
    COMMAND /usr/bin/python3 -Bu "${CMAKE_CURRENT_SOURCE_DIR}/origin_case.py" $<TARGET_FILE:ntfs_local_service>)
  set_tests_properties(local_origin PROPERTIES LABELS "ntfs_local" RUN_SERIAL TRUE TIMEOUT 120)

  get_target_property(engine_sources bridgefs SOURCES)
  get_target_property(engine_dir bridgefs SOURCE_DIR)
  list(TRANSFORM engine_sources PREPEND "${engine_dir}/" REGEX "^[^/]")
  # Optional packing experiment only. Resolve the system SDK stub explicitly,
  # never an alternate library installed by a package manager.
  execute_process(COMMAND /usr/bin/xcrun --sdk macosx --show-sdk-path
    OUTPUT_VARIABLE lab_sdk OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
  if(NOT EXISTS "${lab_sdk}/usr/lib/libz.tbd")
    message(FATAL_ERROR "The macOS SDK system compression stub is required for the metadata lab")
  endif()
  add_library(bridgefs_metadata STATIC ${engine_sources} appledouble.cpp)
  target_include_directories(bridgefs_metadata PUBLIC $<TARGET_PROPERTY:bridgefs,INCLUDE_DIRECTORIES>
                             PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_compile_features(bridgefs_metadata PUBLIC cxx_std_20)
  target_compile_options(bridgefs_metadata PRIVATE $<TARGET_PROPERTY:bridgefs,COMPILE_OPTIONS>)
  target_compile_definitions(bridgefs_metadata PUBLIC DISKBRIDGE_METADATA_LAB
                             $<TARGET_PROPERTY:bridgefs,INTERFACE_COMPILE_DEFINITIONS>
                             PRIVATE $<TARGET_PROPERTY:bridgefs,COMPILE_DEFINITIONS>)
  target_link_libraries(bridgefs_metadata PRIVATE "${lab_sdk}/usr/lib/libz.tbd")
  add_executable(ntfs_metadata_service private.cpp)
  target_link_libraries(ntfs_metadata_service PRIVATE bridgefs_metadata)
  target_compile_options(ntfs_metadata_service PRIVATE -Wall -Wextra -Wpedantic -Werror)
  add_test(NAME local_appledouble
    COMMAND /usr/bin/python3 -Bu "${CMAKE_CURRENT_SOURCE_DIR}/appledouble.py" $<TARGET_FILE:ntfs_metadata_service>)
  set_tests_properties(local_appledouble PROPERTIES LABELS "ntfs_local" RUN_SERIAL TRUE TIMEOUT 150)
  add_test(NAME local_appledouble_native
    COMMAND /usr/bin/python3 -Bu "${CMAKE_CURRENT_SOURCE_DIR}/appledouble_native.py"
            $<TARGET_FILE:ntfs_metadata_service> $<TARGET_FILE:ntfs_local_service>)
  set_tests_properties(local_appledouble_native PROPERTIES LABELS "ntfs_local" RUN_SERIAL TRUE TIMEOUT 90)
  add_executable(ntfs_metadata_recovery appledouble_recovery.cpp)
  target_link_libraries(ntfs_metadata_recovery PRIVATE bridgefs_metadata)
  target_include_directories(ntfs_metadata_recovery PRIVATE "${PROJECT_SOURCE_DIR}/native/tests")
  target_compile_options(ntfs_metadata_recovery PRIVATE -Wall -Wextra -Wpedantic -Werror)
  add_test(NAME local_appledouble_recovery
    COMMAND /usr/bin/python3 -Bu "${CMAKE_CURRENT_SOURCE_DIR}/appledouble_recovery.py" $<TARGET_FILE:ntfs_metadata_recovery>)
  set_tests_properties(local_appledouble_recovery PROPERTIES LABELS "ntfs_local" RUN_SERIAL TRUE TIMEOUT 180)
  add_test(NAME local_origin_mixed
    COMMAND /usr/bin/python3 -Bu "${CMAKE_CURRENT_SOURCE_DIR}/appledouble_recovery.py"
            $<TARGET_FILE:ntfs_metadata_recovery> --mixed)
  set_tests_properties(local_origin_mixed PROPERTIES LABELS "ntfs_local" RUN_SERIAL TRUE TIMEOUT 120)
  add_executable(ntfs_wide_check wide_case.cpp)
  # Read-only 160 GiB sparse fixture, explicit runs only. No mount or device API.
  add_executable(ntfs_wide_engine_check wide_engine_case.cpp)
  # The probe needs a 160 GiB fixture and is only run by explicit request.
  # The whole-volume test creates two disposable regular files.
  foreach(check IN ITEMS probe whole policy lease label)
    add_executable(ntfs_direct_${check} "${PROJECT_SOURCE_DIR}/macos/Direct/tests/${check}_case.cpp")
    target_include_directories(ntfs_direct_${check} PRIVATE "${PROJECT_SOURCE_DIR}/macos/Direct")
    target_link_libraries(ntfs_direct_${check} PRIVATE "-framework DiskArbitration" "-framework CoreFoundation"
      "-framework SystemConfiguration" "-framework IOKit")
  endforeach()
  # This binary requires an explicitly prepared, isolated APFS test directory.
  add_executable(ntfs_wide_io_check wide_io_case.cpp)
  add_test(NAME local_direct_whole
    COMMAND /usr/bin/python3 -Bu "${CMAKE_CURRENT_SOURCE_DIR}/whole.py" $<TARGET_FILE:ntfs_direct_whole>)
  set_tests_properties(local_direct_whole PROPERTIES LABELS "ntfs_local" RUN_SERIAL TRUE TIMEOUT 120)
  add_test(NAME local_direct_label
    COMMAND /usr/bin/python3 -Bu "${CMAKE_CURRENT_SOURCE_DIR}/label.py" $<TARGET_FILE:ntfs_direct_label>)
  set_tests_properties(local_direct_label PROPERTIES LABELS "ntfs_local" RUN_SERIAL TRUE TIMEOUT 120)
  foreach(check IN ITEMS policy lease)
    add_test(NAME local_direct_${check} COMMAND ntfs_direct_${check})
  endforeach()
  foreach(check IN ITEMS ntfs_direct_whole ntfs_direct_probe ntfs_direct_policy ntfs_direct_lease ntfs_direct_label ntfs_wide_check ntfs_wide_io_check ntfs_wide_engine_check)
    target_link_libraries(${check} PRIVATE bridgefs)
    target_compile_options(${check} PRIVATE -fblocks -Wall -Wextra -Wpedantic -Werror -Wno-unused-function)
    target_include_directories(${check} PRIVATE "${PROJECT_SOURCE_DIR}/native/tests")
  endforeach()
  add_test(NAME local_wide COMMAND ntfs_wide_check)
  set_tests_properties(local_wide local_direct_policy local_direct_lease PROPERTIES LABELS "ntfs_local" TIMEOUT 30)
  add_executable(ntfs_collect_check collect_case.cpp)
  target_compile_features(ntfs_collect_check PRIVATE cxx_std_20)
  target_include_directories(ntfs_collect_check PRIVATE "${PROJECT_SOURCE_DIR}/native/tests")
  add_test(NAME local_collect COMMAND ntfs_collect_check)
  add_test(NAME local_scorecard
    COMMAND /usr/bin/python3 -Bu "${CMAKE_CURRENT_SOURCE_DIR}/scorecard_case.py")
  add_test(NAME local_wide_score
    COMMAND /usr/bin/python3 -Bu "${CMAKE_CURRENT_SOURCE_DIR}/wide_score_case.py")
  add_test(NAME local_queue_score
    COMMAND /usr/bin/python3 -Bu "${CMAKE_CURRENT_SOURCE_DIR}/queue_score_case.py")
  set_tests_properties(local_collect local_scorecard local_wide_score local_queue_score PROPERTIES LABELS "ntfs_local" TIMEOUT 15)
  add_executable(ntfs_export_check export_case.cpp)
  target_link_libraries(ntfs_export_check PRIVATE bridgefs)
  target_include_directories(ntfs_export_check PRIVATE "${PROJECT_SOURCE_DIR}/native/tests")
  add_executable(ntfs_retention_check retention.cpp)
  target_link_libraries(ntfs_retention_check PRIVATE bridgefs)
  target_include_directories(ntfs_retention_check PRIVATE "${PROJECT_SOURCE_DIR}/native/tests")
  add_test(NAME local_retention
    COMMAND /usr/bin/python3 -Bu "${CMAKE_CURRENT_SOURCE_DIR}/retention.py" $<TARGET_FILE:ntfs_retention_check>)
  set_tests_properties(local_retention PROPERTIES LABELS "ntfs_local" RUN_SERIAL TRUE TIMEOUT 120)
  foreach(test IN ITEMS check guards subtree durable window fences workflow replace_fault wide_fault cleanup_case outcome)
    add_test(NAME local_${test}
      COMMAND /usr/bin/python3 -Bu "${CMAKE_CURRENT_SOURCE_DIR}/${test}.py" $<TARGET_FILE:ntfs_local_service>)
    set_tests_properties(local_${test} PROPERTIES LABELS "ntfs_local" RUN_SERIAL TRUE TIMEOUT 150)
  endforeach()
endif()
