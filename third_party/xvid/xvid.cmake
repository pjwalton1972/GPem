# The decoder, as a library, for GPem's two builds
file(GLOB_RECURSE XVID_SOURCES ${CMAKE_CURRENT_LIST_DIR}/*.c)
add_library(xvid STATIC ${XVID_SOURCES})
set_target_properties(xvid PROPERTIES POSITION_INDEPENDENT_CODE ON C_VISIBILITY_PRESET hidden C_STANDARD 99) # in later C, bool is taken
target_include_directories(xvid PRIVATE ${CMAKE_CURRENT_LIST_DIR})
target_compile_definitions(xvid PRIVATE ARCH_IS_GENERIC ARCH_IS_LITTLE_ENDIAN $<IF:$<EQUAL:${CMAKE_SIZEOF_VOID_P},8>,ARCH_IS_64BIT,ARCH_IS_32BIT>)
if(MSVC)
  target_compile_options(xvid PRIVATE /W0 /O2)
else()
  target_compile_options(xvid PRIVATE -w -O2 -fno-strict-aliasing -fwrapv)
endif()
