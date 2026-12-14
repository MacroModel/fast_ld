cmake_minimum_required(VERSION 3.20)
project(fast_ld VERSION 1.2.1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(FAST_LD_NATIVE_ARCH "Enable -march=native for maximum host SIMD throughput" ON)
option(FAST_LD_ENABLE_ASAN "Enable AddressSanitizer + UndefinedBehaviorSanitizer" OFF)
option(FAST_LD_STATIC_RUNTIME "Statically link libstdc++ and libgcc for portable Linux release binaries" OFF)

set(FAST_LD_X86_ISA "" CACHE STRING "Explicit x86-64 instruction set for portable builds")
set_property(CACHE FAST_LD_X86_ISA PROPERTY STRINGS "" x86_64 x86_64_ssse3 x86_64_avx2 x86_64_avx512)
if(NOT FAST_LD_X86_ISA STREQUAL "")
	if(FAST_LD_NATIVE_ARCH OR MSVC OR NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|X86_64|amd64|AMD64)$")
		message(FATAL_ERROR "FAST_LD_X86_ISA needs a GNU-style x86-64 compiler and FAST_LD_NATIVE_ARCH=OFF")
	endif()
	if("${CMAKE_CXX_FLAGS} ${CMAKE_CXX_FLAGS_RELEASE}" MATCHES "(^|[ \t])(-m[^ \t]+|-Xclang)")
		message(FATAL_ERROR "Do not combine FAST_LD_X86_ISA with separate machine flags")
	endif()
	set(fld_isa_flags -march=x86-64)
	if(FAST_LD_X86_ISA STREQUAL "x86_64_ssse3")
		list(APPEND fld_isa_flags -mssse3)
	elseif(FAST_LD_X86_ISA STREQUAL "x86_64_avx2")
		list(APPEND fld_isa_flags -mavx2)
	elseif(FAST_LD_X86_ISA STREQUAL "x86_64_avx512")
		list(APPEND fld_isa_flags -mavx512f -mavx512bw -mavx512vl -mprefer-vector-width=512)
	elseif(NOT FAST_LD_X86_ISA STREQUAL "x86_64")
		message(FATAL_ERROR "Unsupported FAST_LD_X86_ISA: ${FAST_LD_X86_ISA}")
	endif()
endif()

set(FAST_LD_FAST_IO_DIR "" CACHE PATH "Optional local path to fast_io repository or include/ directory")
set(FAST_LD_FAST_IO_GIT_REPO "https://github.com/MacroModel/fast_io_new.git" CACHE STRING "Git repository for fast_io FetchContent")
# Always pin to an immutable 40-char Git commit SHA (never a floating branch) for reproducible builds.
# f36a2a12 uses an AArch64-only "+w" asm constraint on SSE2 in blake2.h
# and blake3.h. Keep x86 builds on the previous working headers.
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|X86_64|amd64|AMD64|i[3-6]86|x86)$")
	set(FAST_LD_DEFAULT_FAST_IO_REV "37ea3f7a720bea777b7a6ddd2171af9f2f6340a6")
else()
	set(FAST_LD_DEFAULT_FAST_IO_REV "f36a2a120a8be40ff552f53011f0e476944bb57c")
endif()
set(FAST_LD_FAST_IO_GIT_TAG "${FAST_LD_DEFAULT_FAST_IO_REV}" CACHE STRING "Pinned Git commit SHA for fast_io FetchContent")

if(FAST_LD_FAST_IO_DIR)
	if(EXISTS "${FAST_LD_FAST_IO_DIR}/include/fast_io.h")
		set(FAST_LD_FAST_IO_INCLUDE_DIR "${FAST_LD_FAST_IO_DIR}/include")
	elseif(EXISTS "${FAST_LD_FAST_IO_DIR}/fast_io.h")
		set(FAST_LD_FAST_IO_INCLUDE_DIR "${FAST_LD_FAST_IO_DIR}")
	else()
		message(FATAL_ERROR "FAST_LD_FAST_IO_DIR='${FAST_LD_FAST_IO_DIR}' does not contain fast_io.h or include/fast_io.h")
	endif()
else()
	include(FetchContent)
	FetchContent_Declare(
		fast_io
		GIT_REPOSITORY "${FAST_LD_FAST_IO_GIT_REPO}"
		GIT_TAG "${FAST_LD_FAST_IO_GIT_TAG}"
		GIT_SUBMODULES ""
		SOURCE_SUBDIR include
	)
	FetchContent_MakeAvailable(fast_io)
	set(FAST_LD_FAST_IO_INCLUDE_DIR "${fast_io_SOURCE_DIR}/include")
endif()

add_library(fast_ld_api INTERFACE)
target_include_directories(fast_ld_api INTERFACE
	"${CMAKE_CURRENT_SOURCE_DIR}/include"
	"${FAST_LD_FAST_IO_INCLUDE_DIR}"
)

find_package(Threads REQUIRED)
target_link_libraries(fast_ld_api INTERFACE Threads::Threads ${CMAKE_DL_LIBS})

set(FAST_LD_SOURCES
	src/fast_ld/lto_engine.cc
	src/fast_ld/elf_x86_64.cc
	src/fast_ld/elf_i386.cc
	src/fast_ld/elf_arm64.cc
	src/fast_ld/elf_arm32.cc
	src/fast_ld/elf_riscv.cc
	src/fast_ld/elf_loongarch.cc
	src/fast_ld/elf_ppc.cc
	src/fast_ld/elf_other_isas.cc
	src/fast_ld/wasm_targets.cc
	src/fast_ld/coff_targets.cc
	src/fast_ld/macho_targets.cc
	src/fast_ld/aout_targets.cc
)

add_library(fast_ld_lib STATIC ${FAST_LD_SOURCES})
target_link_libraries(fast_ld_lib PUBLIC fast_ld_api)

add_executable(fld src/fast_ld/main.cc)
target_link_libraries(fld PRIVATE fast_ld_lib)

foreach(tgt fast_ld_lib fld)
	if(MSVC)
		target_compile_options(${tgt} PRIVATE /EHsc /W3 /O2)
	else()
		target_compile_options(${tgt} PRIVATE -Wall -Wextra -Wpedantic -Wno-unused-parameter)
		if(CMAKE_BUILD_TYPE STREQUAL "Release" OR CMAKE_BUILD_TYPE STREQUAL "RelWithDebInfo")
			target_compile_options(${tgt} PRIVATE -O3 -ffunction-sections -fdata-sections)
			if(NOT APPLE)
				target_compile_options(${tgt} PRIVATE -fno-semantic-interposition)
			endif()
			if(FAST_LD_NATIVE_ARCH)
				if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(arm64|aarch64|ARM64)$")
					target_compile_options(${tgt} PRIVATE -mcpu=native)
				else()
					target_compile_options(${tgt} PRIVATE -march=native)
				endif()
			endif()
		endif()
		if(fld_isa_flags)
			target_compile_options(${tgt} PRIVATE ${fld_isa_flags})
		endif()
		if(FAST_LD_ENABLE_ASAN)
			target_compile_options(${tgt} PRIVATE -fsanitize=address,undefined -fno-sanitize-recover=all -g)
			target_link_options(${tgt} PRIVATE -fsanitize=address,undefined)
		endif()
	endif()
endforeach()

if(FAST_LD_STATIC_RUNTIME AND NOT MSVC AND NOT APPLE)
	target_link_options(fld PRIVATE -static-libstdc++ -static-libgcc)
endif()

if(NOT WIN32)
	# Build `fld-wrapper.so` LD_PRELOAD interposer for `fld -run <command>` (never sanitize wrapper injected into foreign binaries!)
	add_library(fld-wrapper SHARED src/fast_ld/fld_wrapper.cc)
	set_target_properties(fld-wrapper PROPERTIES PREFIX "" OUTPUT_NAME "fld-wrapper")
	target_compile_options(fld-wrapper PRIVATE -O2 -Wall -Wextra -Wpedantic)
	target_link_libraries(fld-wrapper PRIVATE ${CMAKE_DL_LIBS})

	# 1. Flat build-dir multi-call symlinks:
	foreach(alias fast_ld ld ld.fld lld ld.lld ld64.lld ld64.fld wasm-ld lld-link fld-link ld.aout)
		add_custom_command(TARGET fld POST_BUILD
			COMMAND ${CMAKE_COMMAND} -E create_symlink fld "$<TARGET_FILE_DIR:fld>/${alias}"
			VERBATIM
		)
	endforeach()

	# 2. Ready-to-use Drop-In `lld` Replacement Prefix (`<build>/replace_lld/bin/{ld,lld,ld.lld,ld64.lld,lld-link,wasm-ld,ld.aout}`)
	# 3. Ready-to-use Drop-In `fld` Replacement Prefix (`<build>/replace_fld/{bin,lib/fld,libexec/fld}`)
	add_custom_command(TARGET fld POST_BUILD
		COMMAND ${CMAKE_COMMAND} -E make_directory
			"$<TARGET_FILE_DIR:fld>/replace_lld/bin"
			"$<TARGET_FILE_DIR:fld>/replace_fld/bin"
			"$<TARGET_FILE_DIR:fld>/replace_fld/lib/fld"
			"$<TARGET_FILE_DIR:fld>/replace_fld/libexec/fld"
		COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:fld>" "$<TARGET_FILE_DIR:fld>/replace_lld/bin/lld"
		COMMAND ${CMAKE_COMMAND} -E create_symlink lld "$<TARGET_FILE_DIR:fld>/replace_lld/bin/ld.lld"
		COMMAND ${CMAKE_COMMAND} -E create_symlink lld "$<TARGET_FILE_DIR:fld>/replace_lld/bin/ld"
		COMMAND ${CMAKE_COMMAND} -E create_symlink lld "$<TARGET_FILE_DIR:fld>/replace_lld/bin/ld64.lld"
		COMMAND ${CMAKE_COMMAND} -E create_symlink lld "$<TARGET_FILE_DIR:fld>/replace_lld/bin/lld-link"
		COMMAND ${CMAKE_COMMAND} -E create_symlink lld "$<TARGET_FILE_DIR:fld>/replace_lld/bin/wasm-ld"
		COMMAND ${CMAKE_COMMAND} -E create_symlink lld "$<TARGET_FILE_DIR:fld>/replace_lld/bin/ld.aout"
		COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:fld>" "$<TARGET_FILE_DIR:fld>/replace_fld/bin/fld"
		COMMAND ${CMAKE_COMMAND} -E create_symlink fld "$<TARGET_FILE_DIR:fld>/replace_fld/bin/fast_ld"
		COMMAND ${CMAKE_COMMAND} -E create_symlink fld "$<TARGET_FILE_DIR:fld>/replace_fld/bin/ld.fld"
		COMMAND ${CMAKE_COMMAND} -E create_symlink fld "$<TARGET_FILE_DIR:fld>/replace_fld/bin/ld64.fld"
		COMMAND ${CMAKE_COMMAND} -E create_symlink fld "$<TARGET_FILE_DIR:fld>/replace_fld/bin/fld-link"
		COMMAND ${CMAKE_COMMAND} -E create_symlink fld "$<TARGET_FILE_DIR:fld>/replace_fld/bin/wasm-ld"
		COMMAND ${CMAKE_COMMAND} -E create_symlink fld "$<TARGET_FILE_DIR:fld>/replace_fld/bin/ld"
		COMMAND ${CMAKE_COMMAND} -E create_symlink fld "$<TARGET_FILE_DIR:fld>/replace_fld/bin/ld.aout"
		COMMAND ${CMAKE_COMMAND} -E create_symlink ../../bin/fld "$<TARGET_FILE_DIR:fld>/replace_fld/libexec/fld/ld"
		VERBATIM
	)
	add_custom_command(TARGET fld-wrapper POST_BUILD
		COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:fld>/replace_fld/lib/fld"
		COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:fld-wrapper>" "$<TARGET_FILE_DIR:fld>/replace_fld/lib/fld/$<TARGET_FILE_NAME:fld-wrapper>"
		COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:fld-wrapper>" "$<TARGET_FILE_DIR:fld>/replace_fld/lib/fld/fld-wrapper.so"
		VERBATIM
	)
endif()
