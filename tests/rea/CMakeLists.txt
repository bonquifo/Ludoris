# The REA runner against a self-owned stand-in for Node.js (label `rea`), and the shipped copy of REA on the self-built
# Unity fixtures (label `rea_real`, skips when they are absent).
# Not linked to ludoris_options: the runner gives its child a PATH of System32 only, and a child built with
# AddressSanitizer would not find the sanitizer's DLL there.
add_executable(ludoris-fake-node fake_node.cpp)
target_compile_features(ludoris-fake-node PRIVATE cxx_std_20)
target_compile_definitions(ludoris-fake-node PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
target_compile_options(ludoris-fake-node PRIVATE /W4 /WX /permissive- /utf-8 /EHsc)
ludoris_add_test(ludoris_rea_tests LABELS rea SOURCES rea_runner_test.cpp LINK ludoris_inspection ludoris_storage ludoris_platform ludoris_domain)
add_dependencies(ludoris_rea_tests ludoris-fake-node)
target_compile_definitions(ludoris_rea_tests PRIVATE
  LUDORIS_FAKE_NODE=L"$<TARGET_FILE:ludoris-fake-node>" LUDORIS_REA_LOCK=L"${CMAKE_SOURCE_DIR}/third_party/rea/rea.lock.json")
ludoris_add_test(ludoris_rea_real_tests LABELS rea_real SOURCES rea_real_test.cpp LINK ludoris_inspection ludoris_storage ludoris_platform ludoris_domain)
target_link_libraries(ludoris_rea_real_tests PRIVATE iphlpapi ws2_32 psapi)
target_compile_definitions(ludoris_rea_real_tests PRIVATE LUDORIS_REPO_ROOT="${CMAKE_SOURCE_DIR}")
