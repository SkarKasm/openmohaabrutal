#
# Voxel gore and blood runs (code/cgame/cg_gore.cpp, code/cgame/gore): no game, no renderer
#

add_executable(test_gore_mesh
    ${SOURCE_DIR}/tests/test_gore_mesh.cpp
    ${SOURCE_DIR}/cgame/cg_gore.cpp
    ${SOURCE_DIR}/cgame/gore/gorecore.cpp
    ${SOURCE_DIR}/cgame/gore/bloodruns.cpp
)

add_test(NAME test_gore_mesh COMMAND test_gore_mesh)
set_tests_properties(test_gore_mesh PROPERTIES TIMEOUT 60)
