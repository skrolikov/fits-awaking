cmake_minimum_required(VERSION 3.28)
project(FireInTheSky VERSION 0.3.0 LANGUAGES CXX)

if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC" AND CMAKE_GENERATOR MATCHES "Ninja")
    set(fits_showincludes_dir "${CMAKE_BINARY_DIR}/CMakeFiles/FitsShowIncludes")
    file(MAKE_DIRECTORY "${fits_showincludes_dir}")
    file(WRITE "${fits_showincludes_dir}/probe.h" "
")
    file(WRITE "${fits_showincludes_dir}/probe.cpp" "#include \"probe.h\"
")
    execute_process(
        COMMAND "${CMAKE_CXX_COMPILER}" /nologo /showIncludes /c probe.cpp
        WORKING_DIRECTORY "${fits_showincludes_dir}"
        OUTPUT_VARIABLE fits_showincludes_output
        ERROR_VARIABLE fits_showincludes_error
        RESULT_VARIABLE fits_showincludes_result
        ENCODING NONE)
    if(NOT fits_showincludes_result EQUAL 0 OR NOT fits_showincludes_output MATCHES "(^|
)([^:
][^:
]+:[^:
]*[^: 
][^: 
]:?[ \t]+)([A-Za-z]:\\\\|\\./|\\.\\\\|/)")
        message(FATAL_ERROR "Cannot detect MSVC header dependency prefix: ${fits_showincludes_error}")
    endif()
    set(CMAKE_CXX_CL_SHOWINCLUDES_PREFIX "${CMAKE_MATCH_2}")
    set(CMAKE_CL_SHOWINCLUDES_PREFIX "${CMAKE_MATCH_2}")
endif()

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

find_package(SDL3 CONFIG REQUIRED)
find_package(volk CONFIG REQUIRED)
find_package(VulkanHeaders CONFIG REQUIRED)
find_package(VulkanMemoryAllocator CONFIG REQUIRED)
find_package(glm CONFIG REQUIRED)
find_package(spdlog CONFIG REQUIRED)
find_package(Jolt CONFIG REQUIRED)
find_package(unofficial-openfbx CONFIG REQUIRED)
find_program(GLSLC glslc HINTS "$ENV{VULKAN_SDK}/Bin" REQUIRED)

find_package(Threads REQUIRED)
add_library(fits_world src/world/Planet.cpp src/world/Camera.cpp src/world/TerrainStreaming.cpp src/world/TerrainDensity.cpp src/world/VolumeMesher.cpp src/world/Foliage.cpp src/world/Climate.cpp src/world/Biome.cpp src/world/Atmosphere.cpp src/world/TreeLibrary.cpp src/world/GrassLibrary.cpp src/world/Celestial.cpp src/world/TerrainMaterial.cpp src/world/Hydrology.cpp src/world/WaterSurface.cpp src/world/CharacterAssets.cpp src/world/PhysicalCharacter.cpp src/ui/VisorMenu.cpp)
target_include_directories(fits_world PUBLIC src)
target_sources(fits_world PRIVATE src/world/TreeImpostor.cpp)
target_sources(fits_world PRIVATE src/world/Watershed.cpp src/world/WorldGeneration.cpp)
target_sources(fits_world PRIVATE src/world/WorldSeed.cpp src/world/Geology.cpp)
target_sources(fits_world PRIVATE src/world/ClimateField.cpp)
target_sources(fits_world PRIVATE src/world/Erosion.cpp)
target_sources(fits_world PRIVATE src/world/SurfaceMorphology.cpp)
target_sources(fits_world PRIVATE src/world/Rocks.cpp)
target_sources(fits_world PRIVATE src/world/BiomeSurvey.cpp)
target_link_libraries(fits_world PUBLIC glm::glm Jolt::Jolt unoffical::openfbx::openfbx Threads::Threads windowscodecs ole32)
target_compile_definitions(fits_world PUBLIC GLM_FORCE_DEPTH_ZERO_TO_ONE GLM_FORCE_RADIANS)

add_executable(fits
    src/main.cpp
    src/render/VulkanRenderer.cpp
    src/render/VulkanDevice.cpp
    src/render/VulkanResources.cpp
    src/render/VulkanTerrain.cpp
    src/render/VulkanRocks.cpp
    src/render/VulkanFoliage.cpp
    src/render/VulkanCharacter.cpp
    src/render/VulkanCampfire.cpp
    src/render/VulkanShadows.cpp
    src/render/VulkanWater.cpp
    src/render/VulkanAtmosphere.cpp
    src/render/VulkanPostProcess.cpp
    src/render/VulkanHiZ.cpp
    src/render/VulkanSupport.cpp
    src/render/Allocator.cpp
    src/render/VisorOverlay.cpp)
target_link_libraries(fits PRIVATE fits_world SDL3::SDL3 volk::volk Vulkan::Headers GPUOpen::VulkanMemoryAllocator spdlog::spdlog gdi32 user32)
target_compile_definitions(fits PRIVATE VK_NO_PROTOTYPES VMA_STATIC_VULKAN_FUNCTIONS=0 VMA_DYNAMIC_VULKAN_FUNCTIONS=1 SDL_MAIN_HANDLED)
set_target_properties(fits PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set_property(TARGET fits APPEND PROPERTY LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/assets/terrain/terrain.pack")
set_property(TARGET fits APPEND PROPERTY LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/assets/biomes/default-sites.csv")

foreach(shader planet.vert planet.frag planet-detailed.frag planet-diag.frag planet-orbit.frag companion.frag rock.vert rock.frag water.vert water.frag foliage.vert foliage.frag foliage-shadow.frag grass.vert grass.frag sky.vert sky.frag character.vert character.frag post.vert post.frag loglum.frag campfire.vert campfire.frag flame.vert flame.frag ui.vert ui.frag hiz.comp)
    set(output "${CMAKE_BINARY_DIR}/bin/shaders/${shader}.spv")
    add_custom_command(OUTPUT "${output}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/bin/shaders"
        COMMAND "${GLSLC}" --target-env=vulkan1.3 -O "${CMAKE_CURRENT_SOURCE_DIR}/shaders/${shader}" -o "${output}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/shaders/${shader}"
            "${CMAKE_CURRENT_SOURCE_DIR}/src/world/TerrainSurfaceModel.inc"
            "${CMAKE_CURRENT_SOURCE_DIR}/src/world/RockStructure.inc"
            "${CMAKE_CURRENT_SOURCE_DIR}/src/world/BiomeCatalog.inc"
            "${CMAKE_CURRENT_SOURCE_DIR}/src/world/BiomeModel.inc"
            "${CMAKE_CURRENT_SOURCE_DIR}/src/world/ForestModel.inc"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/biome.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-detailed/noise.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-detailed/clouds.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-detailed/shadows.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-detailed/material-sampling.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-detailed/biome-materials.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-detailed/triplanar-materials.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-detailed/snow.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-detailed/camera-bodies.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-detailed/surface-geometry.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-detailed/material-selection.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-detailed/surface-composition.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-detailed/surface-lighting.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet/palettes.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet/tone-map.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet/surface-state.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet/geometry-diagnostic.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet/material-selection.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet/material-sampling.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet/material-diagnostic.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet/lighting.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/src/world/TerrainMaterials.inc"
            "${CMAKE_CURRENT_SOURCE_DIR}/src/world/TerrainPalettes.inc"
        VERBATIM)
    list(APPEND SHADER_OUTPUTS "${output}")
endforeach()
# Material LOD tiers: 0=Low, 1=Medium, 2=High. Tier 3 (Ultra) is the base
# planet-detailed.frag.spv above (FITS_MAT_TIER defaults to 3). Same shared
# source, so tiers never drift; only the compile-time DCE differs.
foreach(matTier 0 1 2)
    set(tierOutput "${CMAKE_BINARY_DIR}/bin/shaders/planet-detailed-tier${matTier}.spv")
    add_custom_command(OUTPUT "${tierOutput}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/bin/shaders"
        COMMAND "${GLSLC}" --target-env=vulkan1.3 -O -DFITS_MAT_TIER=${matTier} "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-detailed.frag" -o "${tierOutput}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-detailed.frag"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-detailed/noise.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-detailed/clouds.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-detailed/shadows.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-detailed/material-sampling.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-detailed/biome-materials.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-detailed/triplanar-materials.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-detailed/snow.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-detailed/camera-bodies.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-detailed/surface-geometry.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-detailed/material-selection.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-detailed/surface-composition.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-detailed/surface-lighting.glsl"
        VERBATIM)
    list(APPEND SHADER_OUTPUTS "${tierOutput}")
endforeach()
foreach(diagStep 1 2 3 4 5)
    set(diagOutput "${CMAKE_BINARY_DIR}/bin/shaders/planet-diag2-step${diagStep}.spv")
    add_custom_command(OUTPUT "${diagOutput}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/bin/shaders"
        COMMAND "${GLSLC}" --target-env=vulkan1.3 -O -DFITS_DIAG_STEPS=${diagStep} "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-diag2.frag" -o "${diagOutput}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-diag2.frag"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-detailed/noise.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-detailed/clouds.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-detailed/shadows.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-detailed/material-sampling.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-detailed/biome-materials.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-detailed/triplanar-materials.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-detailed/snow.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-detailed/camera-bodies.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-detailed/surface-geometry.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-detailed/material-selection.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-detailed/surface-composition.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-detailed/surface-lighting.glsl"
        VERBATIM)
    list(APPEND SHADER_OUTPUTS "${diagOutput}")
endforeach()
# A/B: step 2 with early_fragment_tests disabled, to isolate the driver pathology
set(diagOutput "${CMAKE_BINARY_DIR}/bin/shaders/planet-diag2-step2-noearly.spv")
add_custom_command(OUTPUT "${diagOutput}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/bin/shaders"
    COMMAND "${GLSLC}" --target-env=vulkan1.3 -O -DFITS_DIAG_STEPS=2 -DFITS_EARLY_FX=0 "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-diag2.frag" -o "${diagOutput}"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-diag2.frag"
        "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-detailed/noise.glsl"
        "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-detailed/clouds.glsl"
        "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-detailed/shadows.glsl"
        "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-detailed/material-sampling.glsl"
        "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-detailed/biome-materials.glsl"
        "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-detailed/triplanar-materials.glsl"
        "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-detailed/snow.glsl"
        "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-detailed/camera-bodies.glsl"
        "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-detailed/surface-geometry.glsl"
    VERBATIM)
list(APPEND SHADER_OUTPUTS "${diagOutput}")
# Fine bisect: camera-bodies only (only=1) vs +surface-geometry (only=2)
foreach(diagOnly 1 2)
    set(diag3Output "${CMAKE_BINARY_DIR}/bin/shaders/planet-diag3-only${diagOnly}.spv")
    add_custom_command(OUTPUT "${diag3Output}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/bin/shaders"
        COMMAND "${GLSLC}" --target-env=vulkan1.3 -O -DFITS_DIAG_ONLY=${diagOnly} "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-diag3.frag" -o "${diag3Output}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-diag3.frag"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-detailed/camera-bodies.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-detailed/surface-geometry.glsl"
        VERBATIM)
    list(APPEND SHADER_OUTPUTS "${diag3Output}")
endforeach()
# Surface-geometry branch isolation
foreach(diagSkip 0 1 2)
    set(diag4Output "${CMAKE_BINARY_DIR}/bin/shaders/planet-diag4-skip${diagSkip}.spv")
    add_custom_command(OUTPUT "${diag4Output}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/bin/shaders"
        COMMAND "${GLSLC}" --target-env=vulkan1.3 -O -DFITS_DIAG_SKIP=${diagSkip} "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-diag4.frag" -o "${diag4Output}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-diag4.frag"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-detailed/camera-bodies.glsl"
        VERBATIM)
    list(APPEND SHADER_OUTPUTS "${diag4Output}")
endforeach()
# Surface-composition branch isolation (bits: 1=forest, 2=gravel-triplanar, 4=waves, 8=hydro)
foreach(diag5Skip 0 1 2 4 8)
    set(diag5Output "${CMAKE_BINARY_DIR}/bin/shaders/planet-diag5-skip${diag5Skip}.spv")
    add_custom_command(OUTPUT "${diag5Output}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/bin/shaders"
        COMMAND "${GLSLC}" --target-env=vulkan1.3 -O -DFITS_DIAG5_SKIP=${diag5Skip} "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-diag5.frag" -o "${diag5Output}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-diag5.frag"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-detailed/camera-bodies.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-detailed/surface-geometry.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-detailed/material-selection.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/planet-detailed/material-sampling.glsl"
        VERBATIM)
    list(APPEND SHADER_OUTPUTS "${diag5Output}")
endforeach()
add_custom_target(fits_shaders DEPENDS ${SHADER_OUTPUTS})
add_dependencies(fits fits_shaders)

add_custom_command(TARGET fits POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/biomes/default-sites.csv"
        "$<TARGET_FILE_DIR:fits>/biome-sites.csv"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/trees"
        "$<TARGET_FILE_DIR:fits>/assets/trees"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/terrain"
        "$<TARGET_FILE_DIR:fits>/assets/terrain"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/grass"
        "$<TARGET_FILE_DIR:fits>/assets/grass"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/models/beach_campfire_gltf"
        "$<TARGET_FILE_DIR:fits>/assets/models/beach_campfire_gltf"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/models/kikuyu_grass_wiljearqx_ue_mid/Textures"
        "$<TARGET_FILE_DIR:fits>/assets/models/kikuyu_grass_wiljearqx_ue_mid/Textures"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/models/wild_grass_vlkhcbxia_ue_mid/Textures"
        "$<TARGET_FILE_DIR:fits>/assets/models/wild_grass_vlkhcbxia_ue_mid/Textures"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/models/ribbon_grass_tbdpec3r_ue_mid/Textures"
        "$<TARGET_FILE_DIR:fits>/assets/models/ribbon_grass_tbdpec3r_ue_mid/Textures"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/models/wild_grass_vczndjqja_ue_mid/Textures"
        "$<TARGET_FILE_DIR:fits>/assets/models/wild_grass_vczndjqja_ue_mid/Textures"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/models/dry_grass_tbbqejqr_ue_mid/Textures"
        "$<TARGET_FILE_DIR:fits>/assets/models/dry_grass_tbbqejqr_ue_mid/Textures"
    COMMAND ${CMAKE_COMMAND} -E make_directory
        "$<TARGET_FILE_DIR:fits>/assets/animations/Characters/UEFN_Mannequin/Meshes"
    COMMAND ${CMAKE_COMMAND} -E make_directory
        "$<TARGET_FILE_DIR:fits>/assets/animations/_FixedPistol/Idle"
    COMMAND ${CMAKE_COMMAND} -E make_directory
        "$<TARGET_FILE_DIR:fits>/assets/animations/_FixedPistol/Crouch"
    COMMAND ${CMAKE_COMMAND} -E make_directory
        "$<TARGET_FILE_DIR:fits>/assets/animations/_FixedPistol/Walk"
    COMMAND ${CMAKE_COMMAND} -E make_directory
        "$<TARGET_FILE_DIR:fits>/assets/animations/_FixedPistol/Run"
    COMMAND ${CMAKE_COMMAND} -E make_directory
        "$<TARGET_FILE_DIR:fits>/assets/animations/_FixedPistol/Sprint"
    COMMAND ${CMAKE_COMMAND} -E make_directory
        "$<TARGET_FILE_DIR:fits>/assets/animations/_FixedPistol/Jump"
    COMMAND ${CMAKE_COMMAND} -E make_directory
        "$<TARGET_FILE_DIR:fits>/assets/animations/_FixedRifle/Idle"
    COMMAND ${CMAKE_COMMAND} -E make_directory
        "$<TARGET_FILE_DIR:fits>/assets/animations/_FixedRifle/Walk"
    COMMAND ${CMAKE_COMMAND} -E make_directory
        "$<TARGET_FILE_DIR:fits>/assets/models/characters"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/animations/Characters/UEFN_Mannequin/Meshes/SKM_UEFN_Mannequin.FBX"
        "$<TARGET_FILE_DIR:fits>/assets/animations/Characters/UEFN_Mannequin/Meshes/SKM_UEFN_Mannequin.FBX"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/animations/_FixedPistol/Idle/M_Neutral_Stand_Idle_Loop_Pistol.FBX"
        "$<TARGET_FILE_DIR:fits>/assets/animations/_FixedPistol/Idle/M_Neutral_Stand_Idle_Loop_Pistol.FBX"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/animations/_FixedPistol/Idle/M_Neutral_Crouch_Idle_Loop_Pistol.FBX"
        "$<TARGET_FILE_DIR:fits>/assets/animations/_FixedPistol/Idle/M_Neutral_Crouch_Idle_Loop_Pistol.FBX"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/animations/_FixedPistol/Crouch/M_Neutral_Crouch_Loop_F_Pistol.FBX"
        "$<TARGET_FILE_DIR:fits>/assets/animations/_FixedPistol/Crouch/M_Neutral_Crouch_Loop_F_Pistol.FBX"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/animations/_FixedPistol/Crouch/M_Neutral_Crouch_Loop_B_Pistol.FBX"
        "$<TARGET_FILE_DIR:fits>/assets/animations/_FixedPistol/Crouch/M_Neutral_Crouch_Loop_B_Pistol.FBX"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/animations/_FixedPistol/Crouch/M_Neutral_Crouch_Loop_LL_Pistol.FBX"
        "$<TARGET_FILE_DIR:fits>/assets/animations/_FixedPistol/Crouch/M_Neutral_Crouch_Loop_LL_Pistol.FBX"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/animations/_FixedPistol/Crouch/M_Neutral_Crouch_Loop_RR_Pistol.FBX"
        "$<TARGET_FILE_DIR:fits>/assets/animations/_FixedPistol/Crouch/M_Neutral_Crouch_Loop_RR_Pistol.FBX"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/animations/_FixedPistol/Walk/M_Neutral_Walk_Loop_F_Pistol.FBX"
        "$<TARGET_FILE_DIR:fits>/assets/animations/_FixedPistol/Walk/M_Neutral_Walk_Loop_F_Pistol.FBX"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/animations/_FixedPistol/Walk/M_Neutral_Walk_Loop_B_Pistol.FBX"
        "$<TARGET_FILE_DIR:fits>/assets/animations/_FixedPistol/Walk/M_Neutral_Walk_Loop_B_Pistol.FBX"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/animations/_FixedPistol/Walk/M_Neutral_Walk_Loop_LL_Pistol.FBX"
        "$<TARGET_FILE_DIR:fits>/assets/animations/_FixedPistol/Walk/M_Neutral_Walk_Loop_LL_Pistol.FBX"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/animations/_FixedPistol/Walk/M_Neutral_Walk_Loop_RR_Pistol.FBX"
        "$<TARGET_FILE_DIR:fits>/assets/animations/_FixedPistol/Walk/M_Neutral_Walk_Loop_RR_Pistol.FBX"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/animations/_FixedPistol/Run/M_Neutral_Run_Loop_F_Pistol.FBX"
        "$<TARGET_FILE_DIR:fits>/assets/animations/_FixedPistol/Run/M_Neutral_Run_Loop_F_Pistol.FBX"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/animations/_FixedPistol/Run/M_Neutral_Run_Loop_B_Pistol.FBX"
        "$<TARGET_FILE_DIR:fits>/assets/animations/_FixedPistol/Run/M_Neutral_Run_Loop_B_Pistol.FBX"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/animations/_FixedPistol/Run/M_Neutral_Run_Loop_LL_Pistol.FBX"
        "$<TARGET_FILE_DIR:fits>/assets/animations/_FixedPistol/Run/M_Neutral_Run_Loop_LL_Pistol.FBX"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/animations/_FixedPistol/Run/M_Neutral_Run_Loop_RR_Pistol.FBX"
        "$<TARGET_FILE_DIR:fits>/assets/animations/_FixedPistol/Run/M_Neutral_Run_Loop_RR_Pistol.FBX"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/animations/_FixedPistol/Sprint/M_Neutral_Sprint_Loop_F_Pistol.FBX"
        "$<TARGET_FILE_DIR:fits>/assets/animations/_FixedPistol/Sprint/M_Neutral_Sprint_Loop_F_Pistol.FBX"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/animations/_FixedPistol/Jump/M_Neutral_Jump_F_Start_Run_Lfoot_Pistol.FBX"
        "$<TARGET_FILE_DIR:fits>/assets/animations/_FixedPistol/Jump/M_Neutral_Jump_F_Start_Run_Lfoot_Pistol.FBX"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/animations/_FixedPistol/Jump/M_Neutral_Jump_Loop_Fall_Pistol.FBX"
        "$<TARGET_FILE_DIR:fits>/assets/animations/_FixedPistol/Jump/M_Neutral_Jump_Loop_Fall_Pistol.FBX"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/animations/_FixedPistol/Jump/M_Neutral_Jump_F_Land_Stand_Light_Lfoot_Pistol.FBX"
        "$<TARGET_FILE_DIR:fits>/assets/animations/_FixedPistol/Jump/M_Neutral_Jump_F_Land_Stand_Light_Lfoot_Pistol.FBX"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/animations/_FixedRifle/Idle/M_Neutral_Stand_Idle_Loop_Rifle.FBX"
        "$<TARGET_FILE_DIR:fits>/assets/animations/_FixedRifle/Idle/M_Neutral_Stand_Idle_Loop_Rifle.FBX"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/animations/_FixedRifle/Walk/M_Neutral_Walk_Loop_F_Rifle.FBX"
        "$<TARGET_FILE_DIR:fits>/assets/animations/_FixedRifle/Walk/M_Neutral_Walk_Loop_F_Rifle.FBX"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/models/characters/Mannequin.fbx"
        "$<TARGET_FILE_DIR:fits>/assets/models/characters/Mannequin.fbx"
    COMMENT "Copy runtime assets beside fits.exe")

include(CTest)
add_executable(fits_bake_terrain EXCLUDE_FROM_ALL tools/bake-terrain/bake_terrain_pack.cpp)
target_link_libraries(fits_bake_terrain PRIVATE windowscodecs ole32)
set_target_properties(fits_bake_terrain PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(FITS_TARGETS fits fits_world fits_bake_terrain)
if(BUILD_TESTING)
    find_package(Catch2 CONFIG REQUIRED)
    add_executable(fits_tests tests/PlanetTests.cpp tests/CameraTests.cpp tests/TerrainStreamingTests.cpp tests/TerrainDensityTests.cpp tests/FoliageTests.cpp tests/AtmosphereTests.cpp tests/CelestialTests.cpp tests/TerrainMaterialTests.cpp tests/PhysicalCharacterTests.cpp tests/BiomeTests.cpp tests/HydrologyTests.cpp tests/WaterSurfaceTests.cpp tests/VisorMenuTests.cpp tests/GraphicsSettingsTests.cpp)
    target_link_libraries(fits_tests PRIVATE fits_world SDL3::SDL3 Catch2::Catch2WithMain)
    target_sources(fits_tests PRIVATE tests/WatershedTests.cpp)
    target_sources(fits_tests PRIVATE tests/GeologyTests.cpp)
    target_sources(fits_tests PRIVATE tests/ClimateFieldTests.cpp)
    target_sources(fits_tests PRIVATE tests/ErosionTests.cpp)
    target_sources(fits_tests PRIVATE tests/SurfaceMorphologyTests.cpp)
    target_sources(fits_tests PRIVATE tests/RocksTests.cpp)
    target_sources(fits_tests PRIVATE tests/RockStructureTests.cpp)
    set_target_properties(fits_tests PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
    include(Catch)
    catch_discover_tests(fits_tests)
    list(APPEND FITS_TARGETS fits_tests)
endif()

foreach(target IN LISTS FITS_TARGETS)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /permissive- /utf-8)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endforeach()
