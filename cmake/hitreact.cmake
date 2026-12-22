# HitReact (code/hitreact) on Jolt Physics (code/thirdparty/JoltPhysics): the active ragdolls
# in the client game. Built as one static library and linked into cgame.
#
# Keep -ffp-contract=off (and SSE4.2 on x86): the results are tuned with these flags.

if(TARGET hitreact)
    return()
endif()

set(JOLT_ROOT ${SOURCE_DIR}/thirdparty/JoltPhysics)
set(HITREACT_DIR ${SOURCE_DIR}/hitreact)

file(GLOB_RECURSE JOLT_SOURCES ${JOLT_ROOT}/Jolt/*.cpp)
list(FILTER JOLT_SOURCES EXCLUDE REGEX ".*/Jolt/Compute/(DX12|VK|MTL)/.*")
list(FILTER JOLT_SOURCES EXCLUDE REGEX ".*/Jolt/Renderer/.*")

add_library(hitreact STATIC
    ${HITREACT_DIR}/hr_humanoid.c
    ${HITREACT_DIR}/hr_physics.cpp
    ${JOLT_SOURCES}
)

target_include_directories(hitreact PUBLIC ${HITREACT_DIR})
target_include_directories(hitreact PRIVATE ${JOLT_ROOT})
set_target_properties(hitreact PROPERTIES
    POSITION_INDEPENDENT_CODE ON
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
    C_VISIBILITY_PRESET hidden
    CXX_VISIBILITY_PRESET hidden
)
target_compile_definitions(hitreact PRIVATE NDEBUG)

if(MSVC)
    target_compile_options(hitreact PRIVATE /fp:precise /W0)
else()
    target_compile_options(hitreact PRIVATE -O2 -ffp-contract=off -fno-strict-aliasing -w)
    if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64|i.86|x86)$")
        target_compile_definitions(hitreact PRIVATE JPH_USE_SSE4_1 JPH_USE_SSE4_2)
        target_compile_options(hitreact PRIVATE -msse4.2 -mpopcnt)
    endif()
endif()
