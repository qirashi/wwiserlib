# Catch2 must be built with the same standard to enable std::string_view support.
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(FetchContent)
FetchContent_Declare(Catch2
    GIT_REPOSITORY https://github.com/catchorg/Catch2.git
    GIT_TAG v3.7.1
    GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(Catch2)

add_executable(wwiser_tests
    bank_builder.h
    sample_banks.h
    testdata_files.h
    tree_helpers.h
    edit_tests.cpp
    format_tests.cpp
    golden_tests.cpp
    hierarchy_tests.cpp
    hirc_tests.cpp
    names_db_tests.cpp
    names_tests.cpp
    package_tests.cpp
    structure_tests.cpp
    parser_tests.cpp
    reader_tests.cpp
    reference_tests.cpp
    soundbanks_info_tests.cpp
    value_tests.cpp
    wem_tests.cpp
    writer_tests.cpp
)
target_link_libraries(wwiser_tests PRIVATE wwiser::wwiser wwiser_warnings Catch2::Catch2WithMain)

# Banks and wwiser reference dumps for golden_tests.cpp (not in git).
set(WWISER_TESTDATA_DIR "${PROJECT_SOURCE_DIR}/testdata" CACHE PATH "Banks with reference dumps")
target_compile_definitions(wwiser_tests PRIVATE
    WWISER_TESTDATA_DIR="${WWISER_TESTDATA_DIR}"
    WWISER_TESTS_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data")

include(Catch)
catch_discover_tests(wwiser_tests)
