
add_library(munit "${CMAKE_CURRENT_SOURCE_DIR}/munit/munit.c")
target_include_directories(munit PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/munit")

# MinGW's tmpfile() fails in some Windows/MSYS environments. MUnit uses it
# only to buffer test stderr, so disable that optional capture on Windows.
if(WIN32)
	target_compile_definitions(munit PRIVATE MUNIT_NO_BUFFER)
endif()

set(CHIAKI_UNIT_SOURCES
				main.c
				http.c
				rpcrypt.c
				gkcrypt.c
				takion.c
				seqnum.c
				keystate.c
				feedback.c
				reorderqueue.c
				fec.c
				test_log.c
				test_log.h
				bitstream.c
				regist.c)

if(NOT CHIAKI_LIB_ENABLE_MBEDTLS)
	list(APPEND CHIAKI_UNIT_SOURCES aia.c)
endif()

if(CHIAKI_ENABLE_FFMPEG_DECODER)
	list(APPEND CHIAKI_UNIT_SOURCES ffmpegdecoder.c)
endif()

add_executable(chiaki-unit ${CHIAKI_UNIT_SOURCES})
add_test(NAME unit COMMAND chiaki-unit)

target_link_libraries(chiaki-unit chiaki-lib munit)
# takion.c speaks the console side of the protocol, which needs the generated takion.pb.h
target_include_directories(chiaki-unit PRIVATE "$<TARGET_PROPERTY:chiaki-lib,INCLUDE_DIRECTORIES>")

if(CHIAKI_ENABLE_FFMPEG_DECODER)
	target_link_libraries(chiaki-unit FFMPEG::avcodec FFMPEG::avutil)
endif()

if(CHIAKI_ENABLE_GUI)
	find_package(Threads REQUIRED)
	find_package(Qt6 REQUIRED COMPONENTS Core Widgets Concurrent Network Quick Qml)

	add_executable(chiaki-psnlifecycle psnlifecycle.cpp ../gui/res/resources.qrc)
	set_target_properties(chiaki-psnlifecycle PROPERTIES AUTOMOC ON AUTORCC ON)
	target_include_directories(chiaki-psnlifecycle PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../gui/include")
	target_link_libraries(chiaki-psnlifecycle PRIVATE Qt6::Quick Qt6::Qml chiaki-lib)
	target_compile_features(chiaki-psnlifecycle PRIVATE cxx_std_17)
	add_test(NAME psnlifecycle COMMAND chiaki-psnlifecycle "${CMAKE_CURRENT_SOURCE_DIR}/../gui/src/qml")

	add_executable(chiaki-psnhostmatch psnhostmatch.cpp)
	target_include_directories(chiaki-psnhostmatch PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../gui/include")
	target_link_libraries(chiaki-psnhostmatch PRIVATE Qt6::Core)
	add_test(NAME psnhostmatch COMMAND chiaki-psnhostmatch)

	add_executable(chiaki-psnrecovery psnrecovery.cpp)
	target_include_directories(chiaki-psnrecovery PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../gui/include")
	target_link_libraries(chiaki-psnrecovery PRIVATE Qt6::Core chiaki-lib)
	add_test(NAME psnrecovery COMMAND chiaki-psnrecovery)

	add_executable(chiaki-psncredentials psncredentials.cpp)
	target_include_directories(chiaki-psncredentials PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../gui/include")
	target_link_libraries(chiaki-psncredentials PRIVATE Qt6::Core)
	add_test(NAME psncredentials COMMAND chiaki-psncredentials)

	# Exercise the production response slots with an isolated fake profile
	# and a requester that cannot contact PSN.
	add_executable(chiaki-psnresponses psnresponses.cpp
		../gui/src/psntoken.cpp ../gui/src/psnaccountid.cpp
		../gui/include/psntoken.h ../gui/include/psnaccountid.h
		../gui/include/jsonrequester.h ../gui/include/settings.h)
	set_target_properties(chiaki-psnresponses PROPERTIES AUTOMOC ON)
	target_compile_features(chiaki-psnresponses PRIVATE cxx_std_17)
	target_include_directories(chiaki-psnresponses PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../gui/include")
	target_link_libraries(chiaki-psnresponses PRIVATE Qt6::Core Qt6::Network chiaki-lib)
	add_test(NAME psnresponses COMMAND chiaki-psnresponses)

	add_executable(chiaki-audiooutputring audiooutputring.cpp)
	target_include_directories(chiaki-audiooutputring PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../gui/include")
	target_link_libraries(chiaki-audiooutputring PRIVATE Qt6::Core)
	add_test(NAME audiooutputring COMMAND chiaki-audiooutputring)

	add_executable(chiaki-laptopinput laptopinput.cpp)
	target_include_directories(chiaki-laptopinput PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../gui/include")
	target_link_libraries(chiaki-laptopinput PRIVATE chiaki-lib Qt6::Core)
	target_compile_features(chiaki-laptopinput PRIVATE cxx_std_17)
	add_test(NAME laptopinput COMMAND chiaki-laptopinput)

	add_library(chiaki-frame-test STATIC ../gui/src/framediagnostics.cpp)
	target_include_directories(chiaki-frame-test PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/../gui/include")
	target_link_libraries(chiaki-frame-test PUBLIC Threads::Threads)
	target_compile_features(chiaki-frame-test PUBLIC cxx_std_17)
	add_executable(chiaki-laptopdialog laptopdialog.cpp ../gui/src/laptopdialog.cpp ../gui/include/settings.h)
	set_target_properties(chiaki-laptopdialog PROPERTIES AUTOMOC ON)
	target_link_libraries(chiaki-laptopdialog PRIVATE chiaki-frame-test chiaki-lib Qt6::Widgets)
	add_test(NAME laptopdialog COMMAND chiaki-laptopdialog)

	add_executable(chiaki-framediagnostics framediagnostics.cpp)
	target_link_libraries(chiaki-framediagnostics PRIVATE chiaki-frame-test)
	add_test(NAME framediagnostics COMMAND chiaki-framediagnostics)

	add_executable(chiaki-presentationqueue presentationqueue.cpp)
	target_include_directories(chiaki-presentationqueue PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../gui/include")
	target_link_libraries(chiaki-presentationqueue PRIVATE chiaki-frame-test chiaki-lib FFMPEG::avcodec FFMPEG::avutil Threads::Threads)
	target_compile_features(chiaki-presentationqueue PRIVATE cxx_std_17)
	add_test(NAME presentationqueue COMMAND chiaki-presentationqueue)

	if(APPLE)
		add_executable(chiaki-macsetup macsetup.cpp)
		target_include_directories(chiaki-macsetup PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../gui/include")
		target_link_libraries(chiaki-macsetup PRIVATE Qt6::Core Qt6::Network)
		target_compile_features(chiaki-macsetup PRIVATE cxx_std_17)
		add_test(NAME macsetup COMMAND chiaki-macsetup)

		add_executable(chiaki-macpreferences macpreferences.cpp)
		target_include_directories(chiaki-macpreferences PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../gui/include")
		target_link_libraries(chiaki-macpreferences PRIVATE Qt6::Core chiaki-lib)
		target_compile_features(chiaki-macpreferences PRIVATE cxx_std_17)
		add_test(NAME macpreferences COMMAND chiaki-macpreferences)

		add_executable(chiaki-framestudy framestudy.cpp)
		target_link_libraries(chiaki-framestudy PRIVATE chiaki-frame-test chiaki-lib Qt6::Concurrent FFMPEG::avcodec FFMPEG::avutil)
		add_test(NAME framestudy COMMAND chiaki-framestudy)

		add_executable(chiaki-reorderreplay reorderreplay.c)
		target_link_libraries(chiaki-reorderreplay PRIVATE chiaki-lib)
		target_compile_features(chiaki-reorderreplay PRIVATE c_std_11)
		add_test(NAME reorderreplay COMMAND chiaki-reorderreplay)

		if(Python3_EXECUTABLE)
			add_test(NAME frameanalysis COMMAND "${Python3_EXECUTABLE}" -B
				"${CMAKE_CURRENT_SOURCE_DIR}/../script/analyze_frame_study.py" --self-test)
		endif()

		add_executable(chiaki-videotoolboxframe videotoolboxframe.cpp)
		target_include_directories(chiaki-videotoolboxframe PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../gui/include")
		target_link_libraries(chiaki-videotoolboxframe PRIVATE FFMPEG::avutil)
		target_compile_features(chiaki-videotoolboxframe PRIVATE cxx_std_17)
		add_test(NAME videotoolboxframe COMMAND chiaki-videotoolboxframe)
		set_tests_properties(videotoolboxframe PROPERTIES SKIP_RETURN_CODE 77)
	endif()

	add_executable(chiaki-periodicgap periodicgap.cpp)
	target_include_directories(chiaki-periodicgap PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../gui/include")
	target_compile_features(chiaki-periodicgap PRIVATE cxx_std_17)
	add_test(NAME periodicgap COMMAND chiaki-periodicgap)

	add_executable(chiaki-presentationwait presentationwait.cpp)
	target_include_directories(chiaki-presentationwait PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../gui/include")
	target_compile_features(chiaki-presentationwait PRIVATE cxx_std_17)
	target_link_libraries(chiaki-presentationwait PRIVATE Threads::Threads)
	add_test(NAME presentationwait COMMAND chiaki-presentationwait)
endif()
