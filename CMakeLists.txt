cmake_minimum_required(VERSION 3.24) # Oldest CMake with FetchContent's FIND_PACKAGE_ARGS.

project(market LANGUAGES CXX) # Names the project and enables only C++.

add_library(market source/market.cpp) # Builds the market library from its source file.
target_include_directories(market PUBLIC include) # Lets the library and its users include market.hpp.
target_compile_features(market PUBLIC cxx_std_20) # Requires C++20, which std::format needs.
set_target_properties(market PROPERTIES CXX_EXTENSIONS OFF) # Uses standard C++ instead of the GNU dialect.

if(MSVC) # Checks for Microsoft's compiler, which has its own flags.
	target_compile_options(market PRIVATE /W4) # Enables a high warning level.
else() # Handles GCC and Clang.
	target_compile_options(market PRIVATE -Wall -Wextra -Wpedantic) # Enables the common warnings.
endif() # Ends the compiler check.

include(CTest) # Adds the BUILD_TESTING option, on by default, and enables ctest.

if(PROJECT_IS_TOP_LEVEL AND BUILD_TESTING) # Skips the tests when another project includes this one.
	include(FetchContent) # Provides the commands that download dependencies.
	FetchContent_Declare( # Describes where to get Catch2, the test framework.
		Catch2 # The name of the dependency.
		GIT_REPOSITORY https://github.com/catchorg/Catch2.git # The repository to download from.
		GIT_TAG v3.16.1 # The exact release to download.
		GIT_SHALLOW TRUE # Downloads only that release, not the full history.
		FIND_PACKAGE_ARGS 3 # Prefers an installed Catch2 v3 over downloading.
	) # Ends the description of Catch2.
	FetchContent_MakeAvailable(Catch2) # Finds or downloads Catch2 and defines its targets.

	add_executable(market_tests test/market_tests.cpp) # Builds the test program.
	target_link_libraries(market_tests PRIVATE market Catch2::Catch2WithMain) # Links the library and Catch2's main().

	include(Catch) # Provides catch_discover_tests.
	catch_discover_tests(market_tests DISCOVERY_MODE PRE_TEST) # Registers each test case when ctest runs, not at build time.
endif() # Ends the test section.
