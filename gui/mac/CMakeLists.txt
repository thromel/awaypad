# C/C++ version definitions inherited from the root are invalid Swift flags.
set_property(DIRECTORY PROPERTY COMPILE_DEFINITIONS "")
file(GLOB AWAYPAD_SWIFT_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*.swift")
add_library(AwayPadNative STATIC ${AWAYPAD_SWIFT_SOURCES})
set_target_properties(AwayPadNative PROPERTIES
	AUTOMOC OFF AUTORCC OFF
	Swift_LANGUAGE_VERSION 5)
target_compile_options(AwayPadNative PRIVATE -parse-as-library)
if(CMAKE_GENERATOR MATCHES "^Ninja")
	# Unlike Xcode, Ninja does not pass the macOS deployment target to swiftc.
	target_compile_options(AwayPadNative PRIVATE -target "arm64-apple-macosx${CMAKE_OSX_DEPLOYMENT_TARGET}")
endif()
