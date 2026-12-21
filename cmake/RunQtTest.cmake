# Runs one Qt Test program, writes its log to a file, and prints the file.
#
#   cmake -DTEST_EXE=<program> -DTEST_LOG=<file> -P RunQtTest.cmake
#
# On Windows (MSYS2 UCRT64, Qt 6.12), a Qt Test program writes no text to
# stdout, also with "-o -,txt". It writes its log only to a file. So ctest -V
# and --output-on-failure showed nothing. This script gives that text to
# ctest. The exit code of the script is 0 only when the test passes.
if(NOT TEST_EXE OR NOT TEST_LOG)
    message(FATAL_ERROR "RunQtTest.cmake: set TEST_EXE and TEST_LOG")
endif()

# An old log must not show as the result of this run.
file(REMOVE "${TEST_LOG}")
execute_process(COMMAND "${TEST_EXE}" -o "${TEST_LOG},txt"
                RESULT_VARIABLE result)

if(EXISTS "${TEST_LOG}")
    file(READ "${TEST_LOG}" log)
    message(NOTICE "${log}")
else()
    message(NOTICE "RunQtTest.cmake: the test wrote no log to ${TEST_LOG}")
endif()

# result is a number, or a text such as "Exit code 0xc0000005" for a crash.
if(NOT result STREQUAL "0")
    message(FATAL_ERROR "RunQtTest.cmake: ${TEST_EXE} failed: ${result}")
endif()
