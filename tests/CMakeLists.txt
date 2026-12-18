# GoogleTest suites for herald_core.
include(GoogleTest)

# herald_add_test(<name> <sources...>)
#
# Creates a GoogleTest executable <name> from <sources>, links it against
# herald_core and gtest_main, and registers every TEST it contains with CTest.
function(herald_add_test name)
  add_executable(${name} ${ARGN})
  target_link_libraries(${name} PRIVATE herald_core gtest_main)
  gtest_discover_tests(${name})
endfunction()

herald_add_test(smoke test_smoke.cpp)
herald_add_test(envelope test_envelope.cpp)
herald_add_test(messages test_messages.cpp)
herald_add_test(sync test_sync.cpp)
herald_add_test(call_state test_call_state_machine.cpp)
herald_add_test(file_transfer test_file_transfer.cpp)
