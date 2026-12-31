cmake_minimum_required(VERSION 3.25)

project(vk_triangle VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Embed debug info in object files (/Z7) instead of using a compiler PDB.
# This avoids the mspdbsrv PDB server, which cannot start under the
# sandboxed terminal and also speeds up Debug builds.
if(MSVC)
    set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT Embedded)
endif()

# ---------------------------------------------------------------------------
# Vulkan SDK (loud checks: this project needs Vulkan 1.3 + glslc + validation)
# ---------------------------------------------------------------------------

# Allow a project-local SDK under .tools/VulkanSDK when VULKAN_SDK is not set.
if(NOT "$ENV{VULKAN_SDK}" STREQUAL "")
    set(VK_TRIANGLE_VULKAN_SDK "$ENV{VULKAN_SDK}")
elseif(VULKAN_SDK)
    set(VK_TRIANGLE_VULKAN_SDK "${VULKAN_SDK}")
endif()

if(VK_TRIANGLE_VULKAN_SDK)
    list(APPEND CMAKE_PREFIX_PATH "${VK_TRIANGLE_VULKAN_SDK}")
    if(WIN32)
        set(ENV{VULKAN_SDK} "${VK_TRIANGLE_VULKAN_SDK}")
    endif()
endif()

find_package(Vulkan QUIET)
if(NOT Vulkan_FOUND OR NOT TARGET Vulkan::Vulkan)
    message(FATAL_ERROR
        "\n"
        "Vulkan was not found.\n"
        "\n"
        "Install the LunarG Vulkan SDK from https://vulkan.lunarg.com/sdk/home\n"
        "and make sure the VULKAN_SDK environment variable is set (the SDK\n"
        "installer does this for you). Alternatively, unpack the SDK into\n"
        "  ${CMAKE_SOURCE_DIR}/.tools/VulkanSDK\n"
        "and re-run the configure step.\n"
        "\n"
        "Vulkan_INCLUDE_DIR = ${Vulkan_INCLUDE_DIR}\n"
        "Vulkan_LIBRARY     = ${Vulkan_LIBRARY}\n")
endif()
if(Vulkan_VERSION AND Vulkan_VERSION VERSION_LESS "1.3.204")
    message(FATAL_ERROR
        "\n"
        "Vulkan SDK ${Vulkan_VERSION} is too old for this project (Vulkan 1.3.204 or newer is required).\n"
        "Install a current LunarG Vulkan SDK from https://vulkan.lunarg.com/sdk/home.\n")
endif()

# glslc: found through FindVulkan, or searched next to the SDK.
if(Vulkan_GLSLC_EXECUTABLE)
    set(VK_TRIANGLE_GLSLC "${Vulkan_GLSLC_EXECUTABLE}")
else()
    find_program(VK_TRIANGLE_GLSLC
        NAMES glslc
        HINTS
            "${VK_TRIANGLE_VULKAN_SDK}/Bin"
            "${VK_TRIANGLE_VULKAN_SDK}/bin"
            "$ENV{VULKAN_SDK}/Bin"
            "$ENV{VULKAN_SDK}/bin")
endif()
if(NOT VK_TRIANGLE_GLSLC)
    message(FATAL_ERROR
        "\n"
        "glslc was not found.\n"
        "Install the LunarG Vulkan SDK (it ships glslc in <SDK>/Bin) from\n"
        "https://vulkan.lunarg.com/sdk/home and make sure VULKAN_SDK is set.\n")
endif()

message(STATUS "Vulkan SDK   : ${Vulkan_VERSION} (${Vulkan_INCLUDE_DIR})")
message(STATUS "glslc        : ${VK_TRIANGLE_GLSLC}")

# ---------------------------------------------------------------------------
# Third-party dependencies (fetched on first configure; needs network access)
# ---------------------------------------------------------------------------
include(FetchContent)

set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SDL_INSTALL OFF CACHE BOOL "" FORCE)
FetchContent_Declare(SDL3
    GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
    GIT_TAG release-3.4.22
    GIT_SHALLOW TRUE 
    GIT_SUBMODULES ""
    GIT_PROGRESS TRUE
    EXCLUDE_FROM_ALL
    SYSTEM)
FetchContent_MakeAvailable(SDL3)

set(VK_BOOTSTRAP_TEST OFF CACHE BOOL "" FORCE)
set(VK_BOOTSTRAP_INSTALL OFF CACHE BOOL "" FORCE)
FetchContent_Declare(vk_bootstrap
    GIT_REPOSITORY https://github.com/charles-lunarg/vk-bootstrap.git
    GIT_TAG v1.4.371
    GIT_SHALLOW TRUE 
    GIT_SUBMODULES ""
    GIT_PROGRESS TRUE
    EXCLUDE_FROM_ALL
    SYSTEM)
FetchContent_MakeAvailable(vk_bootstrap)

FetchContent_Declare(vma
    GIT_REPOSITORY https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator.git
    GIT_TAG v3.5.0
    GIT_SHALLOW TRUE 
    GIT_SUBMODULES ""
    GIT_PROGRESS TRUE
    EXCLUDE_FROM_ALL
    SYSTEM)
FetchContent_MakeAvailable(vma)

# fastgltf (glTF loader; downloads simdjson + simdutf single-file releases)
set(FASTGLTF_ENABLE_TESTS OFF CACHE BOOL "" FORCE)
set(FASTGLTF_ENABLE_EXAMPLES OFF CACHE BOOL "" FORCE)
set(FASTGLTF_ENABLE_DOCS OFF CACHE BOOL "" FORCE)
set(FASTGLTF_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
set(FASTGLTF_DOWNLOAD_SIMDJSON ON CACHE BOOL "" FORCE)
set(FASTGLTF_DOWNLOAD_SIMDUTF ON CACHE BOOL "" FORCE)
FetchContent_Declare(fastgltf
    GIT_REPOSITORY https://github.com/spnda/fastgltf.git
    GIT_TAG v1.0.3
    GIT_SHALLOW TRUE
    GIT_SUBMODULES ""
    GIT_PROGRESS TRUE
    EXCLUDE_FROM_ALL
    SYSTEM)
FetchContent_MakeAvailable(fastgltf)

# GLM (header-only math)
set(GLM_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GLM_BUILD_LIBRARY OFF CACHE BOOL "" FORCE)
FetchContent_Declare(glm
    GIT_REPOSITORY https://github.com/g-truc/glm.git
    GIT_TAG 1.0.3
    GIT_SHALLOW TRUE
    GIT_SUBMODULES ""
    GIT_PROGRESS TRUE
    EXCLUDE_FROM_ALL
    SYSTEM)
FetchContent_MakeAvailable(glm)

# meshoptimizer (meshlet building)
set(MESHOPT_BUILD_DEMO_TOOLS OFF CACHE BOOL "" FORCE)
set(MESHOPT_BUILD_GLTFPACK OFF CACHE BOOL "" FORCE)
set(MESHOPT_BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(meshoptimizer
    GIT_REPOSITORY https://github.com/zeux/meshoptimizer.git
    GIT_TAG v0.22
    GIT_SHALLOW TRUE
    GIT_SUBMODULES ""
    GIT_PROGRESS TRUE
    EXCLUDE_FROM_ALL
    SYSTEM)
FetchContent_MakeAvailable(meshoptimizer)

# Jolt Physics v5.7.0 (Slice 3B rigid bodies; CPU only, no GPU backends)
set(CMAKE_POLICY_VERSION_MINIMUM 3.5 CACHE STRING "" FORCE)
set(JPH_BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(INTERPROCEDURAL_OPTIMIZATION OFF CACHE BOOL "" FORCE)
set(JPH_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(JPH_BUILD_VIEWER OFF CACHE BOOL "" FORCE)
set(JPH_BUILD_SAMPLES OFF CACHE BOOL "" FORCE)
set(JPH_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(JPH_USE_DX12 OFF CACHE BOOL "" FORCE)
set(JPH_USE_VK OFF CACHE BOOL "" FORCE)
set(JPH_USE_MTL OFF CACHE BOOL "" FORCE)
set(USE_STATIC_MSVC_RUNTIME_LIBRARY OFF CACHE BOOL "" FORCE)
FetchContent_Declare(jolt
    GIT_REPOSITORY https://github.com/jrouwe/JoltPhysics.git
    GIT_TAG v5.7.0
    GIT_SHALLOW TRUE
    GIT_SUBMODULES ""
    GIT_PROGRESS TRUE
    EXCLUDE_FROM_ALL
    SOURCE_SUBDIR "Build"
    SYSTEM)
FetchContent_MakeAvailable(jolt)
if(TARGET Jolt)
    if(MSVC)
        target_compile_options(Jolt PRIVATE /fp:precise)
    endif()
endif()

# stb (single-header image decode/encode)
FetchContent_Declare(stb
    GIT_REPOSITORY https://github.com/nothings/stb.git
    GIT_TAG 21866938dc8288aec83f31bb02e655a0d3847cd7
    GIT_SHALLOW FALSE
    GIT_SUBMODULES ""
    GIT_PROGRESS TRUE
    EXCLUDE_FROM_ALL
    SOURCE_SUBDIR "no-cmake")
FetchContent_MakeAvailable(stb)

# Dear ImGui v1.93.1 (Slice 4 live control panel; Vulkan + SDL3 backends)
FetchContent_Declare(imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG v1.93.1-docking
    GIT_SHALLOW TRUE
    GIT_SUBMODULES ""
    GIT_PROGRESS TRUE
    EXCLUDE_FROM_ALL)
FetchContent_MakeAvailable(imgui)
message(STATUS "imgui        : ${imgui_SOURCE_DIR}")

# NVIDIA NRD (Slice 2B denoiser; black-box Vulkan API, SPIR-V embedded shaders)
set(CMAKE_POLICY_VERSION_MINIMUM 3.5 CACHE STRING "" FORCE)
set(NRD_NRI OFF CACHE BOOL "" FORCE)
set(NRD_STATIC_LIBRARY ON CACHE BOOL "" FORCE)
set(NRD_EMBEDS_SPIRV_SHADERS ON CACHE BOOL "" FORCE)
if(VULKAN_SDK AND EXISTS "${VULKAN_SDK}/Bin/dxc.exe")
    set(NRD_DXC_CUSTOM_PATH "${VULKAN_SDK}/Bin/dxc.exe" CACHE FILEPATH "" FORCE)
endif()
FetchContent_Declare(nrd
    GIT_REPOSITORY https://github.com/NVIDIA-RTX/NRD.git
    GIT_TAG 8f12a22fc90e6a3c7f5da4c9c3103633c842963a # v4.18.0
    GIT_SHALLOW FALSE
    GIT_PROGRESS TRUE)
FetchContent_MakeAvailable(nrd)

# NVIDIA SHaRC (hash-grid spatial cache for faster less noisy multi-bounce GI)
FetchContent_Declare(sharc
    GIT_REPOSITORY https://github.com/NVIDIA-RTX/SHARC.git
    GIT_TAG 0b9f58bbc8c41736042d4da964830a247e424a00 # v1.6.5.0
    GIT_SHALLOW TRUE
    GIT_PROGRESS TRUE
    EXCLUDE_FROM_ALL
    SOURCE_SUBDIR "no-cmake")
FetchContent_MakeAvailable(sharc)

if(TARGET fastgltf::fastgltf)
    set(VK_TRIANGLE_FASTGLTF_TARGET fastgltf::fastgltf)
elseif(TARGET fastgltf)
    set(VK_TRIANGLE_FASTGLTF_TARGET fastgltf)
else()
    message(FATAL_ERROR "fastgltf CMake target was not created")
endif()

if(TARGET vk-bootstrap::vk-bootstrap)
    set(VK_TRIANGLE_VK_BOOTSTRAP_TARGET vk-bootstrap::vk-bootstrap)
elseif(TARGET vk-bootstrap)
    set(VK_TRIANGLE_VK_BOOTSTRAP_TARGET vk-bootstrap)
else()
    message(FATAL_ERROR "vk-bootstrap CMake target was not created")
endif()

if(TARGET VulkanMemoryAllocator)
    set(VK_TRIANGLE_VMA_TARGET VulkanMemoryAllocator)
elseif(TARGET GPUOpen::VulkanMemoryAllocator)
    set(VK_TRIANGLE_VMA_TARGET GPUOpen::VulkanMemoryAllocator)
else()
    message(FATAL_ERROR "VulkanMemoryAllocator CMake target was not created")
endif()

if(TARGET meshoptimizer)
    set(VK_TRIANGLE_MESHOPTIMIZER_TARGET meshoptimizer)
else()
    message(FATAL_ERROR "meshoptimizer CMake target was not created")
endif()

# ---------------------------------------------------------------------------
# Shaders: glslc -> SPIR-V, placed next to the executable under shaders/
# ---------------------------------------------------------------------------
set(VK_TRIANGLE_SHADER_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/shaders")
set(VK_TRIANGLE_SHADER_STAGING_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated/shaders")
# Optional alternate runtime output directory (e.g. a work build that does not
# collide with a running user-launched vitrine). Normal builds use the binary dir.
if(DEFINED ENV{VK_TRIANGLE_RUNTIME_DIR} AND NOT "$ENV{VK_TRIANGLE_RUNTIME_DIR}" STREQUAL "")
    set(VK_TRIANGLE_RUNTIME_DIR "$ENV{VK_TRIANGLE_RUNTIME_DIR}")
else()
    set(VK_TRIANGLE_RUNTIME_DIR "${CMAKE_BINARY_DIR}")
endif()
set(VK_TRIANGLE_SHADER_RUNTIME_DIR "${VK_TRIANGLE_RUNTIME_DIR}/shaders")
file(MAKE_DIRECTORY "${VK_TRIANGLE_SHADER_STAGING_DIR}" "${VK_TRIANGLE_SHADER_RUNTIME_DIR}")

set(VK_TRIANGLE_SHADER_NAMES
    pbr.vert pbr.frag
    visibility.vert visibility.frag
    resolve.vert resolve.frag
    tonemap.vert tonemap.frag upscale.frag
    cull.comp hiz_build.comp
    exposure_histogram.comp exposure_adapt.comp
    taa.comp gi.comp composite.comp
    volumetric.comp volumetric_temporal.comp neural_mask.comp
    dlss_mvec.comp
    bloom.comp
    sharc_update.comp sharc_resolve.comp sharc_invalidate.comp
    rain_depth.comp rain_update.comp rain.vert rain.frag
    dust.vert dust.frag
    viewmodel.vert viewmodel.frag
    equirect_to_cube.frag irradiance.frag prefilter.frag brdf_lut.frag)
set(VK_TRIANGLE_SHADER_SPV_FILES "")
foreach(shader_name IN LISTS VK_TRIANGLE_SHADER_NAMES)
    set(shader_src "${VK_TRIANGLE_SHADER_SOURCE_DIR}/${shader_name}.glsl")
    set(shader_spv "${VK_TRIANGLE_SHADER_STAGING_DIR}/${shader_name}.spv")
    set(shader_runtime_spv "${VK_TRIANGLE_SHADER_RUNTIME_DIR}/${shader_name}.spv")
    get_filename_component(shader_ext "${shader_name}" LAST_EXT)
    string(SUBSTRING "${shader_ext}" 1 -1 shader_stage)
    add_custom_command(
        OUTPUT "${shader_spv}" "${shader_runtime_spv}"
        COMMAND "${VK_TRIANGLE_GLSLC}" --target-env=vulkan1.3 -I "${sharc_SOURCE_DIR}/include" -fshader-stage=${shader_stage} -O "${shader_src}" -o "${shader_spv}"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${shader_spv}" "${shader_runtime_spv}"
        DEPENDS "${shader_src}"
            "${VK_TRIANGLE_SHADER_SOURCE_DIR}/nrd_helpers.glsl"
            "${VK_TRIANGLE_SHADER_SOURCE_DIR}/lighting_seams.glsl"
            "${VK_TRIANGLE_SHADER_SOURCE_DIR}/hybrid_common.glsl"
            "${VK_TRIANGLE_SHADER_SOURCE_DIR}/sharc_common.glsl"
            "${VK_TRIANGLE_SHADER_SOURCE_DIR}/weather_common.glsl"
            "${VK_TRIANGLE_SHADER_SOURCE_DIR}/waterfall.glsl"
            "${VK_TRIANGLE_SHADER_SOURCE_DIR}/point_lights.glsl"
            "${VK_TRIANGLE_SHADER_SOURCE_DIR}/local_damage.glsl"
            "${VK_TRIANGLE_SHADER_SOURCE_DIR}/ies_lookup.glsl"
            "${VK_TRIANGLE_SHADER_SOURCE_DIR}/rt_alpha.glsl"
            "${VK_TRIANGLE_SHADER_SOURCE_DIR}/cloth_sway.glsl"
            "${VK_TRIANGLE_SHADER_SOURCE_DIR}/foliage_sway.glsl"
        COMMENT "Compiling shader ${shader_name}.glsl"
        VERBATIM)
    list(APPEND VK_TRIANGLE_SHADER_SPV_FILES "${shader_spv}" "${shader_runtime_spv}")
endforeach()

add_custom_target(vk_triangle_shaders ALL DEPENDS ${VK_TRIANGLE_SHADER_SPV_FILES})

# ---------------------------------------------------------------------------
# Executable
# ---------------------------------------------------------------------------
# L10a: vendored Lua 5.4.7 for the scripting runtime (MIT, see external/lua/README.md).
# Only library sources are built; the sandboxed VM opens base/string/table/math only.
add_library(lua_static STATIC
    external/lua/lapi.c
    external/lua/lauxlib.c
    external/lua/lbaselib.c
    external/lua/lcode.c
    external/lua/lcorolib.c
    external/lua/lctype.c
    external/lua/ldblib.c
    external/lua/ldebug.c
    external/lua/ldo.c
    external/lua/ldump.c
    external/lua/lfunc.c
    external/lua/lgc.c
    external/lua/linit.c
    external/lua/liolib.c
    external/lua/llex.c
    external/lua/lmathlib.c
    external/lua/lmem.c
    external/lua/loadlib.c
    external/lua/lobject.c
    external/lua/lopcodes.c
    external/lua/loslib.c
    external/lua/lparser.c
    external/lua/lstate.c
    external/lua/lstring.c
    external/lua/lstrlib.c
    external/lua/ltable.c
    external/lua/ltablib.c
    external/lua/ltm.c
    external/lua/lundump.c
    external/lua/lutf8lib.c
    external/lua/lvm.c
    external/lua/lzio.c)
target_include_directories(lua_static PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/external/lua")
if (MSVC)
    target_compile_options(lua_static PRIVATE /W0)
endif()

add_executable(vk_triangle
    src/main.cpp
    src/game_profile.cpp
    src/job_system.cpp
    src/input_context.cpp
    src/editor_command.cpp
    src/crash_handler.cpp
    src/impact_audio.cpp
    src/ambience_audio.cpp
    src/audio_mixer.cpp
    src/music_assets.cpp
    src/foley_audio.cpp
    src/material_profile.cpp
    src/destruction.cpp
    src/bindless.cpp
    src/meshlet.cpp
    src/nrd_vk.cpp
    src/scene.cpp
    src/asset_contract.cpp
    src/asset_pack.cpp
    src/sdf_world.cpp
    src/sandbox_physics.cpp
    src/accel_struct_manager.cpp
    src/dlss_hook.cpp
    src/dlss_runtime.cpp
    src/llm_client.cpp
    src/llm_grammar.cpp
    src/bc_compress.cpp
    src/sky_pipeline.cpp
    src/nav_grid.cpp
    src/npc.cpp
    src/npc_routine.cpp
    src/npc_reactions.cpp
    src/water_body.cpp
    src/acoustics.cpp
    src/combat.cpp
    src/traversal.cpp
    src/motion.cpp
    src/people.cpp
    src/walk_route.cpp
    src/herd.cpp
    src/stash.cpp
    src/stats.cpp
    src/rigged_model.cpp
    src/photo_cameras.cpp
    src/foliage.cpp
    src/project_manager.cpp
    src/light_meter.cpp
    src/ies_profile.cpp
    src/spline_tool.cpp
    src/road_ribbon.cpp
    src/worn_armor.cpp
    src/weapon_model.cpp
    src/mesh_fracture.cpp
    src/survival.cpp
    src/loading_screen.cpp
    src/breakage.cpp
    src/hand_rig.cpp
    src/first_person_hands.cpp
    src/decal.cpp
    src/fidelity_chart.cpp
    src/flood.cpp
    src/game_ui.cpp
    src/character_creation.cpp
    src/script_runtime.cpp
    src/stb_image_impl.cpp
    src/vma_impl.cpp)

add_dependencies(vk_triangle vk_triangle_shaders)

target_sources(vk_triangle PRIVATE
    "${imgui_SOURCE_DIR}/imgui.cpp"
    "${imgui_SOURCE_DIR}/imgui_draw.cpp"
    "${imgui_SOURCE_DIR}/imgui_tables.cpp"
    "${imgui_SOURCE_DIR}/imgui_widgets.cpp"
    "${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp"
    "${imgui_SOURCE_DIR}/backends/imgui_impl_vulkan.cpp")
target_include_directories(vk_triangle SYSTEM PRIVATE
    "${imgui_SOURCE_DIR}"
    "${imgui_SOURCE_DIR}/backends")

# Keep the exe directly in the build dir (not build/<Config>/) so that
# build/windows-x64-debug/vk_triangle.exe is the run target.
set_target_properties(vk_triangle PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${VK_TRIANGLE_RUNTIME_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${VK_TRIANGLE_RUNTIME_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${VK_TRIANGLE_RUNTIME_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${VK_TRIANGLE_RUNTIME_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL "${VK_TRIANGLE_RUNTIME_DIR}")

target_include_directories(vk_triangle SYSTEM PRIVATE
    "${stb_SOURCE_DIR}"
    "${fastgltf_SOURCE_DIR}/include"
    "${glm_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/external/streamline/include")

target_link_libraries(vk_triangle PRIVATE
    Vulkan::Vulkan
    ${VK_TRIANGLE_VK_BOOTSTRAP_TARGET}
    ${VK_TRIANGLE_VMA_TARGET}
    ${VK_TRIANGLE_FASTGLTF_TARGET}
    ${VK_TRIANGLE_MESHOPTIMIZER_TARGET}
    SDL3::SDL3
    lua_static)

if(WIN32)
    target_link_libraries(vk_triangle PRIVATE winhttp dbghelp)
endif()

if(TARGET glm::glm)
    target_link_libraries(vk_triangle PRIVATE glm::glm)
endif()

# Slice 2B links NRD for the denoiser step (not dispatched yet in 2B-1).
if(TARGET NRD)
    target_link_libraries(vk_triangle PRIVATE NRD)
endif()
if(TARGET Jolt)
    target_link_libraries(vk_triangle PRIVATE Jolt)
endif()

# Standalone bounds/validation test for the asset pack reader (no SDL/Vulkan).
add_executable(asset_pack_bounds_test
    tests/asset_pack_bounds_test.cpp
    src/asset_pack.cpp
    src/stb_image_impl.cpp)
target_include_directories(asset_pack_bounds_test SYSTEM PRIVATE
    "${stb_SOURCE_DIR}")
target_include_directories(asset_pack_bounds_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src")
set_target_properties(asset_pack_bounds_test PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL "${CMAKE_BINARY_DIR}")

# Standalone localized Crack -> Detach -> Collapse bond graph unit test.
add_executable(destruction_graph_test
    tests/destruction_graph_test.cpp
    src/destruction.cpp)
target_include_directories(destruction_graph_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_include_directories(destruction_graph_test SYSTEM PRIVATE
    "${glm_SOURCE_DIR}")
set_target_properties(destruction_graph_test PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL "${CMAKE_BINARY_DIR}")

# Standalone CPU skinning equivalence + throughput test.
add_executable(rig_skin_test
    tests/rig_skin_test.cpp
    src/rigged_model.cpp)
target_include_directories(rig_skin_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_include_directories(rig_skin_test SYSTEM PRIVATE
    "${fastgltf_SOURCE_DIR}/include"
    "${glm_SOURCE_DIR}")
target_link_libraries(rig_skin_test PRIVATE ${VK_TRIANGLE_FASTGLTF_TARGET} Vulkan::Vulkan)
if(TARGET glm::glm)
    target_link_libraries(rig_skin_test PRIVATE glm::glm)
endif()
set_target_properties(rig_skin_test PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL "${CMAKE_BINARY_DIR}")

# Standalone procedural animation pose test (bone lengths, blends, foot IK).
add_executable(animation_pose_test
    tests/animation_pose_test.cpp
    src/rigged_model.cpp
    src/traversal.cpp)
target_include_directories(animation_pose_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_include_directories(animation_pose_test SYSTEM PRIVATE
    "${fastgltf_SOURCE_DIR}/include"
    "${glm_SOURCE_DIR}")
target_link_libraries(animation_pose_test PRIVATE ${VK_TRIANGLE_FASTGLTF_TARGET} Vulkan::Vulkan)
if(TARGET glm::glm)
    target_link_libraries(animation_pose_test PRIVATE glm::glm)
endif()
set_target_properties(animation_pose_test PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL "${CMAKE_BINARY_DIR}")

add_executable(motion_test
    tests/motion_test.cpp
    src/motion.cpp
    src/rigged_model.cpp
    src/traversal.cpp)
target_include_directories(motion_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_include_directories(motion_test SYSTEM PRIVATE
    "${fastgltf_SOURCE_DIR}/include"
    "${glm_SOURCE_DIR}")
target_link_libraries(motion_test PRIVATE ${VK_TRIANGLE_FASTGLTF_TARGET} Vulkan::Vulkan)
if(TARGET glm::glm)
    target_link_libraries(motion_test PRIVATE glm::glm)
endif()

add_executable(frame_guard_test tests/frame_guard_test.cpp)

add_executable(herd_test tests/herd_test.cpp src/herd.cpp src/walk_route.cpp)
target_include_directories(herd_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_include_directories(herd_test SYSTEM PRIVATE "${glm_SOURCE_DIR}")
if(TARGET glm::glm)
    target_link_libraries(herd_test PRIVATE glm::glm)
endif()

add_executable(first_person_hands_test tests/first_person_hands_test.cpp src/first_person_hands.cpp)
target_include_directories(first_person_hands_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_include_directories(first_person_hands_test SYSTEM PRIVATE "${glm_SOURCE_DIR}")
if(TARGET glm::glm)
    target_link_libraries(first_person_hands_test PRIVATE glm::glm)
endif()

add_executable(people_test
    tests/people_test.cpp
    src/people.cpp
    src/walk_route.cpp)
target_include_directories(people_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_include_directories(people_test SYSTEM PRIVATE "${glm_SOURCE_DIR}")
if(TARGET glm::glm)
    target_link_libraries(people_test PRIVATE glm::glm)
endif()

# Standalone atomic-save / read-back test for scene manifests.
add_executable(manifest_save_test
    tests/manifest_save_test.cpp
    src/asset_contract.cpp)
target_include_directories(manifest_save_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_include_directories(manifest_save_test SYSTEM PRIVATE
    "${glm_SOURCE_DIR}")
target_link_libraries(manifest_save_test PRIVATE Vulkan::Vulkan)
set_target_properties(manifest_save_test PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL "${CMAKE_BINARY_DIR}")

# Standalone L7 navigation grid test: tiled dirty rebuild, span, obstacles.
add_executable(nav_grid_test
    tests/nav_grid_test.cpp
    src/nav_grid.cpp
    src/sdf_world.cpp
    src/asset_contract.cpp)
target_include_directories(nav_grid_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_include_directories(nav_grid_test SYSTEM PRIVATE
    "${glm_SOURCE_DIR}")
target_link_libraries(nav_grid_test PRIVATE Vulkan::Vulkan)
set_target_properties(nav_grid_test PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL "${CMAKE_BINARY_DIR}")

# Standalone test: breaking closed, single-sheet, leafy and inside-out meshes.
add_executable(mesh_fracture_test
    tests/mesh_fracture_test.cpp
    src/mesh_fracture.cpp)
target_include_directories(mesh_fracture_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_include_directories(mesh_fracture_test SYSTEM PRIVATE
    "${glm_SOURCE_DIR}")
target_link_libraries(mesh_fracture_test PRIVATE Vulkan::Vulkan)
set_target_properties(mesh_fracture_test PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL "${CMAKE_BINARY_DIR}")

# Standalone test: crafting and farming rules.
add_executable(survival_test
    tests/survival_test.cpp
    src/survival.cpp
    src/stash.cpp)
target_include_directories(survival_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_include_directories(survival_test SYSTEM PRIVATE
    "${glm_SOURCE_DIR}")
target_link_libraries(survival_test PRIVATE Vulkan::Vulkan)
set_target_properties(survival_test PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL "${CMAKE_BINARY_DIR}")

# Standalone test: attributes and skills.
add_executable(stats_test
    tests/stats_test.cpp
    src/stats.cpp)
target_include_directories(stats_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")

# Standalone L13b test: NPC reactions to breaks, smoke, noise and herd panic.
add_executable(npc_reactions_test
    tests/npc_reactions_test.cpp
    src/npc_reactions.cpp)
target_include_directories(npc_reactions_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_include_directories(npc_reactions_test SYSTEM PRIVATE
    "${glm_SOURCE_DIR}")
set_target_properties(npc_reactions_test PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL "${CMAKE_BINARY_DIR}")

# Standalone L12 test: floating targets by density, waves and swimmer state.
add_executable(water_body_test
    tests/water_body_test.cpp
    src/water_body.cpp)
target_include_directories(water_body_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_include_directories(water_body_test SYSTEM PRIVATE
    "${glm_SOURCE_DIR}")
set_target_properties(water_body_test PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL "${CMAKE_BINARY_DIR}")

# Standalone L18 test: GBNF action grammar and strict reply validation.
add_executable(llm_grammar_test
    tests/llm_grammar_test.cpp
    src/llm_grammar.cpp)
target_include_directories(llm_grammar_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src")
set_target_properties(llm_grammar_test PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL "${CMAKE_BINARY_DIR}")

# Standalone L11c test: ambience beds, point sounds, music layers, ducking.
add_executable(ambience_audio_test
    tests/ambience_audio_test.cpp
    src/ambience_audio.cpp
    src/impact_audio.cpp
    src/audio_mixer.cpp
    src/music_assets.cpp
    src/acoustics.cpp)
target_include_directories(ambience_audio_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_include_directories(ambience_audio_test SYSTEM PRIVATE
    "${glm_SOURCE_DIR}")
target_link_libraries(ambience_audio_test PRIVATE SDL3::SDL3)
set_target_properties(ambience_audio_test PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL "${CMAKE_BINARY_DIR}")

# Standalone 2026-12-25 test: synthesized foley banks on the shared mixer.
add_executable(foley_audio_test
    tests/foley_audio_test.cpp
    src/foley_audio.cpp
    src/audio_mixer.cpp)
target_include_directories(foley_audio_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_include_directories(foley_audio_test SYSTEM PRIVATE
    "${glm_SOURCE_DIR}")
target_link_libraries(foley_audio_test PRIVATE SDL3::SDL3)
set_target_properties(foley_audio_test PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL "${CMAKE_BINARY_DIR}")

# Standalone 2026-12-25 test: acoustic occlusion low-pass cut-offs (thick wall vs broken hole).
add_executable(acoustics_lowpass_test
    tests/acoustics_lowpass_test.cpp
    src/acoustics.cpp)
target_include_directories(acoustics_lowpass_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_include_directories(acoustics_lowpass_test SYSTEM PRIVATE
    "${glm_SOURCE_DIR}")
set_target_properties(acoustics_lowpass_test PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL "${CMAKE_BINARY_DIR}")

# Standalone 2026-12-25 test: unified threaded stereo mixer (64-voice cap, pan,
# low-pass, four bus volumes, ducking, mix cost).
add_executable(audio_mixer_test
    tests/audio_mixer_test.cpp
    src/audio_mixer.cpp)
target_include_directories(audio_mixer_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_include_directories(audio_mixer_test SYSTEM PRIVATE
    "${glm_SOURCE_DIR}")
target_link_libraries(audio_mixer_test PRIVATE SDL3::SDL3)
set_target_properties(audio_mixer_test PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL "${CMAKE_BINARY_DIR}")

# Standalone E22 test: calibrated light meter and room lighting grid check.
add_executable(light_meter_test
    tests/light_meter_test.cpp
    src/light_meter.cpp)
target_include_directories(light_meter_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src")
set_target_properties(light_meter_test PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL "${CMAKE_BINARY_DIR}")

# Standalone E20 test: rule-based foliage/rock brush generator, masks, roads,
# deterministic seeds, locks/erase overrides and layer serialization.
add_executable(foliage_test
    tests/foliage_test.cpp
    src/foliage.cpp)
target_include_directories(foliage_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_include_directories(foliage_test SYSTEM PRIVATE
    "${glm_SOURCE_DIR}")
set_target_properties(foliage_test PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL "${CMAKE_BINARY_DIR}")

# Standalone world-editor project store test: slugs, metadata round-trip, rename, duplicate, remove.
add_executable(project_manager_test
    tests/project_manager_test.cpp
    src/project_manager.cpp)
target_include_directories(project_manager_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src")
set_target_properties(project_manager_test PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL "${CMAKE_BINARY_DIR}")

# Standalone E21 test: manual decal textures, tile patches, frames and eviction.
add_executable(decal_test
    tests/decal_test.cpp
    src/decal.cpp)
target_include_directories(decal_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_include_directories(decal_test SYSTEM PRIVATE
    "${glm_SOURCE_DIR}")
set_target_properties(decal_test PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL "${CMAKE_BINARY_DIR}")

# Standalone E22 test: fidelity reference props, frame zone sampling and checklist.
add_executable(fidelity_chart_test
    tests/fidelity_chart_test.cpp
    src/fidelity_chart.cpp)
target_include_directories(fidelity_chart_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_include_directories(fidelity_chart_test SYSTEM PRIVATE
    "${glm_SOURCE_DIR}")
set_target_properties(fidelity_chart_test PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL "${CMAKE_BINARY_DIR}")

# Standalone character creation profile test: real dwarf/roster JSON asset,
# slots, labels and unavailable-art flags (no SDL/Vulkan).
add_executable(character_creation_test
    tests/character_creation_test.cpp
    src/character_creation.cpp)
target_include_directories(character_creation_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src")
set_target_properties(character_creation_test PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${VK_TRIANGLE_RUNTIME_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${VK_TRIANGLE_RUNTIME_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${VK_TRIANGLE_RUNTIME_DIR}")

# Standalone L10b game interface test: strings, prompts, conflicts, settings.
add_executable(game_ui_test
    tests/game_ui_test.cpp
    src/game_ui.cpp
    src/input_context.cpp)
target_include_directories(game_ui_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_include_directories(game_ui_test SYSTEM PRIVATE
    "${glm_SOURCE_DIR}")
set_target_properties(game_ui_test PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL "${CMAKE_BINARY_DIR}")

# Standalone L16c flooding test: rising level, drain, fast-water damage and push.
add_executable(flood_test
    tests/flood_test.cpp
    src/flood.cpp)
target_include_directories(flood_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_include_directories(flood_test SYSTEM PRIVATE
    "${glm_SOURCE_DIR}")
set_target_properties(flood_test PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL "${CMAKE_BINARY_DIR}")

# Standalone P5-2 combat test: 3D swept melee, multi-target, LOS, directional block.
add_executable(combat_sweep_test
    tests/combat_sweep_test.cpp
    src/combat.cpp)
target_include_directories(combat_sweep_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_include_directories(combat_sweep_test SYSTEM PRIVATE
    "${glm_SOURCE_DIR}")
set_target_properties(combat_sweep_test PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL "${CMAKE_BINARY_DIR}")

# Standalone L10a test: sandboxed Lua VM, triggers, editor command bridge and
# error/time-limit handling (no renderer, no SDL).
add_executable(script_runtime_test
    tests/script_runtime_test.cpp
    src/script_runtime.cpp)
target_include_directories(script_runtime_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_include_directories(script_runtime_test SYSTEM PRIVATE
    "${glm_SOURCE_DIR}")
target_link_libraries(script_runtime_test PRIVATE lua_static)
set_target_properties(script_runtime_test PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL "${CMAKE_BINARY_DIR}")

# Copy sample assets next to the executable.
add_custom_command(TARGET vk_triangle POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:vk_triangle>/assets"
    COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/assets"
        "$<TARGET_FILE_DIR:vk_triangle>/assets"
    COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/assets_src"
        "$<TARGET_FILE_DIR:vk_triangle>/assets_src"
    COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/assets_cooked"
        "$<TARGET_FILE_DIR:vk_triangle>/assets_cooked"
    COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/projects"
        "$<TARGET_FILE_DIR:vk_triangle>/projects"
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:vk_triangle>/streamline"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/external/streamline/bin/x64/sl.interposer.dll"
        "${CMAKE_CURRENT_SOURCE_DIR}/external/streamline/bin/x64/sl.common.dll"
        "${CMAKE_CURRENT_SOURCE_DIR}/external/streamline/bin/x64/sl.dlss.dll"
        "${CMAKE_CURRENT_SOURCE_DIR}/external/streamline/bin/x64/sl.dlss_d.dll"
        "${CMAKE_CURRENT_SOURCE_DIR}/external/streamline/bin/x64/sl.dlss_g.dll"
        "${CMAKE_CURRENT_SOURCE_DIR}/external/streamline/bin/x64/sl.reflex.dll"
        "${CMAKE_CURRENT_SOURCE_DIR}/external/streamline/bin/x64/sl.pcl.dll"
        "${CMAKE_CURRENT_SOURCE_DIR}/external/streamline/bin/x64/sl.nis.dll"
        "${CMAKE_CURRENT_SOURCE_DIR}/external/streamline/bin/x64/nvngx_dlss.dll"
        "${CMAKE_CURRENT_SOURCE_DIR}/external/streamline/bin/x64/nvngx_dlssd.dll"
        "${CMAKE_CURRENT_SOURCE_DIR}/external/streamline/bin/x64/nvngx_dlssg.dll"
        "${CMAKE_CURRENT_SOURCE_DIR}/external/streamline/bin/x64/NvLowLatencyVk.dll"
        "$<TARGET_FILE_DIR:vk_triangle>/streamline/"
    COMMENT "Copying assets")

if(MSVC)
    target_compile_options(vk_triangle PRIVATE /W4 /permissive-)
    target_compile_definitions(vk_triangle PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()

message(STATUS "vk_triangle  : ${CMAKE_BINARY_DIR}/vk_triangle.exe")
