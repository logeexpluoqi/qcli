find_package(Threads REQUIRED)

add_executable(test_qcli_core
    test_qcli_core.c
    ${CMAKE_SOURCE_DIR}/qcli.c
)
target_include_directories(test_qcli_core PRIVATE ${CMAKE_SOURCE_DIR})
add_test(NAME qcli_core COMMAND test_qcli_core)

add_executable(test_qshell
    test_qshell.cpp
    ${CMAKE_SOURCE_DIR}/qcli.c
    ${CMAKE_SOURCE_DIR}/qshell.cpp
)
target_include_directories(test_qshell PRIVATE ${CMAKE_SOURCE_DIR})
target_compile_definitions(test_qshell PRIVATE USE_CMDDBG)
target_link_libraries(test_qshell PRIVATE Threads::Threads)
add_test(NAME qshell COMMAND test_qshell)

find_program(PYTHON3_EXECUTABLE NAMES python3)
if(PYTHON3_EXECUTABLE)
    add_test(
        NAME qshell_pty
        COMMAND ${PYTHON3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test_qshell_pty.py $<TARGET_FILE:qcli>
    )
    set_tests_properties(qshell_pty PROPERTIES TIMEOUT 15)
endif()
