vcpkg_from_github(
  OUT_SOURCE_PATH SOURCE_PATH
  REPO twogood/unshield
  REF 1.7.0
  SHA512 705f9cbfecdd1a69af5acbd74e5fe25e5f3bb272a4ceaa18814497bd6d9c2679128f58f3e283da8543f241dab09223f0e54a6f46f7b3e4648265fccaaf265a0a
)
set(UNSHIELD_CMAKE_ARGS "-DUSE_OUR_OWN_MD5=ON")
# unshield chooses its library's type by an option of its own, which `BUILD_SHARED_LIBS` does not reach; and it links
# its MD5's objects, which a static library leaves out: as sources, they are libunshield's.
if(VCPKG_LIBRARY_LINKAGE STREQUAL "static")
    list(APPEND UNSHIELD_CMAKE_ARGS "-DBUILD_STATIC=ON")
    vcpkg_replace_string(
        "${SOURCE_PATH}/lib/CMakeLists.txt"
        "target_link_libraries(libunshield PRIVATE $<TARGET_OBJECTS:md5>)"
        "target_sources(libunshield PRIVATE $<TARGET_OBJECTS:md5>)"
    )
endif()
# The library alone: a static build links the programs against a static glibc, which the release base has none of.
vcpkg_replace_string("${SOURCE_PATH}/CMakeLists.txt" "add_subdirectory(src)" "")

vcpkg_cmake_configure(
  SOURCE_PATH "${SOURCE_PATH}"
  OPTIONS ${UNSHIELD_CMAKE_ARGS}
)
vcpkg_cmake_install()
vcpkg_install_copyright(FILE_LIST "${SOURCE_PATH}/LICENSE")
file(
    REMOVE_RECURSE
    "${CURRENT_PACKAGES_DIR}/debug/include"
    "${CURRENT_PACKAGES_DIR}/debug/share"
    "${CURRENT_PACKAGES_DIR}/lib/cmake"
    "${CURRENT_PACKAGES_DIR}/debug/lib/cmake"
)
vcpkg_fixup_pkgconfig()
