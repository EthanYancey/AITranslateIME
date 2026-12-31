cmake_minimum_required(VERSION 3.25.0)
project(MetasequoiaImePortableTests LANGUAGES CXX)

# A second, deliberately tiny test target holding the server sources that parse untrusted input and
# do not touch a Windows API. The point is that it builds anywhere, with no vcpkg tree and no Boost,
# so CI can run it under AddressSanitizer and UndefinedBehaviorSanitizer on a Linux runner in
# seconds. The full server test executable cannot: it links Boost, curl, sqlite and D2D,
# and a sanitized build of that chain is a long job on a Windows runner.
#
# What belongs here: host-independent logic that reads data the user did not write -- skin packages,
# dictionary files, IPC payloads, config. Add sources as they become separable; anything needing a
# Windows header stays in the main test executable next door.

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
find_package(Threads REQUIRED)

set(SERVER_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../..")

add_executable(portable_tests
    "${CMAKE_CURRENT_SOURCE_DIR}/main.cpp"
    "${SERVER_ROOT}/tests/src/test_input_key_policy.cpp"
    "${SERVER_ROOT}/tests/src/test_task_classes.cpp"
    "${SERVER_ROOT}/src/ipc/event_listener_task_class.cpp"
    "${SERVER_ROOT}/tests/src/test_candidate_view_model.cpp"
    "${SERVER_ROOT}/tests/src/test_candidate_text_policy.cpp"
    "${SERVER_ROOT}/tests/src/test_chinese_ascii_spacing_policy.cpp"
    "${SERVER_ROOT}/tests/src/test_settings_search.cpp"
    "${SERVER_ROOT}/src/settings/native/native_settings_search.cpp"
    "${SERVER_ROOT}/tests/src/test_v_mode_query.cpp"
    "${SERVER_ROOT}/../engine/local_modes/v_mode_query.cpp"
)

target_include_directories(portable_tests PRIVATE "${SERVER_ROOT}" "${SERVER_ROOT}/src" "${SERVER_ROOT}/..")
target_link_libraries(portable_tests PRIVATE Threads::Threads)

if(MSIME_PORTABLE_TESTS_SANITIZE AND NOT MSVC)
    target_compile_options(portable_tests PRIVATE
        -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all -g)
    target_link_options(portable_tests PRIVATE -fsanitize=address,undefined)
endif()

if(MSVC)
    # Standalone project, so the server's directory-wide /utf-8 does not reach it.
    target_compile_options(portable_tests PRIVATE /utf-8)
else()
    target_compile_options(portable_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()

include(CTest)
add_test(NAME portable_tests COMMAND portable_tests)

# AITranslateIME realtime translation core. Same bare-C++ rules as portable_tests:
# no Windows headers, no analytics or network calls, so sanitizers run on Linux.
add_executable(aitranslate_portable_tests
    "${CMAKE_CURRENT_SOURCE_DIR}/../aitranslate/test_ai_translate_portable.cpp"
    "${SERVER_ROOT}/src/ai_translate/language_catalog.cpp"
    "${SERVER_ROOT}/src/ai_translate/term_catalog.cpp"
    "${SERVER_ROOT}/src/ai_translate/translation_flow.cpp"
    "${SERVER_ROOT}/src/ai_translate/cloud_contract.cpp"
    "${SERVER_ROOT}/src/ai_translate/draft_session.cpp"
)
target_include_directories(aitranslate_portable_tests PRIVATE
    "${SERVER_ROOT}" "${SERVER_ROOT}/src" "${SERVER_ROOT}/..")
target_compile_features(aitranslate_portable_tests PRIVATE cxx_std_17)
target_compile_definitions(aitranslate_portable_tests PRIVATE
    AITRANSLATE_REPO_ROOT="${SERVER_ROOT}/..")

if(MSIME_PORTABLE_TESTS_SANITIZE AND NOT MSVC)
    target_compile_options(aitranslate_portable_tests PRIVATE
        -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all -g)
    target_link_options(aitranslate_portable_tests PRIVATE -fsanitize=address,undefined)
endif()

if(MSVC)
    target_compile_options(aitranslate_portable_tests PRIVATE /utf-8)
else()
    target_compile_options(aitranslate_portable_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()

add_test(NAME aitranslate_portable_tests COMMAND aitranslate_portable_tests)
