set(LIBPARITY_CPP_DIR "${SM_EXTERN_DIR}/libparity/engines/cpp"
    CACHE PATH "Directory of libparity's C++ port (its CMakeLists.txt)")

add_subdirectory("${LIBPARITY_CPP_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/libparity")

set_property(TARGET "libparity" PROPERTY FOLDER "External Libraries")
disable_project_warnings("libparity")
