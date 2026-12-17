#include "render/VulkanRenderer.h"
#include "render/ShaderTypes.h"
#include "render/VulkanSupport.h"
#include "render/VisorOverlay.h"
#include "world/WorldSeed.h"
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <spdlog/spdlog.h>
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <utility>
#include <cstddef>
#include <cstdint>

namespace fits
{

    using render_detail::check;
    using render_detail::imageBarrier;
    using render_detail::logDeviceLossDiagnosis;
    using render_detail::kLocalFaces;
    using render_detail::kLocalLights;
    using render_detail::kLocalRadius;
    using render_detail::kLumHeight;
    using render_detail::kLumWidth;
    using render_detail::PushConstants;
    using render_detail::SceneLightingUBO;

    namespace
    {

        float halton(int index, int base)
        {
            float value = 0.0f;
            float fraction = 1.0f;
            while (index > 0)
            {
                fraction /= float(base);
                value += fraction * float(index % base);
                index /= base;
            }
            return value;
        }

    }

    VulkanRenderer::VulkanRenderer(SDL_Window *window, std::shared_ptr<const TerrainSnapshot> terrain, VulkanDiagnostics &diagnostics, bool validation)
        : window_(window), diagnostics_(diagnostics), queuedTerrain_(std::move(terrain))
    {
        try
        {
            check(volkInitialize(), "Load Vulkan");
            createInstance(validation);
            if (!SDL_Vulkan_CreateSurface(window_, instance_, nullptr, &surface_))
                throw std::runtime_error(SDL_GetError());
            createDevice();
            VmaVulkanFunctions functions{};
            functions.vkGetInstanceProcAddr = vkGetInstanceProcAddr;
            functions.vkGetDeviceProcAddr = vkGetDeviceProcAddr;
            VmaAllocatorCreateInfo allocatorInfo{};
            allocatorInfo.physicalDevice = physicalDevice_;
            allocatorInfo.device = device_;
            allocatorInfo.instance = instance_;
            allocatorInfo.vulkanApiVersion = VK_API_VERSION_1_3;
            allocatorInfo.pVulkanFunctions = &functions;
            check(vmaCreateAllocator(&allocatorInfo, &allocator_), "Create GPU allocator");
            createCommands();
            loadTreeAssets();
            loadCharacterAssets(PlanetConfig{});
            uploadTerrain(std::numeric_limits<std::size_t>::max());
            loadCampfire();
            const char *shaderBase = SDL_GetBasePath();
            if (!shaderBase)
                throw std::runtime_error(SDL_GetError());
            visorOverlay_ = std::make_unique<VisorOverlay>(device_, allocator_, queue_, commandPool_, std::filesystem::path(shaderBase) / "shaders");
            resizePending_ = !createSwapchain();
        }
        catch (...)
        {
            cleanup();
            throw;
        }
    }

    VulkanRenderer::~VulkanRenderer() { cleanup(); }

    void VulkanRenderer::setGraphics(const GraphicsSettings &settings)
    {
        if (settings.shadows != graphics_.shadows)
            shadowInitialized_ = false;
        const auto radii = settings.shadowRadii();
        cascadeRadius_ = radii;
        shadowCascades_ = settings.shadowCascades();
        const bool resources = settings.shadowMapSize() != shadowMapSize_ || settings.anisotropy() != appliedAnisotropy_ || settings.terrainMipBias() != appliedTerrainBias_ || settings.grassMipBias() != appliedGrassBias_ || settings.waterSize() != hydrology_.size();
        graphics_ = settings;
        if (resources)
            graphicsDirty_ = true;
    }

    void VulkanRenderer::applyGraphicsResources()
    {
        graphicsDirty_ = false;
        if (graphics_.shadowMapSize() != shadowMapSize_)
        {
            shadowMapSize_ = graphics_.shadowMapSize();
            recreateShadowMap();
        }
        if (graphics_.anisotropy() != appliedAnisotropy_ || graphics_.terrainMipBias() != appliedTerrainBias_ || graphics_.grassMipBias() != appliedGrassBias_)
        {
            recreateMaterialSamplers();
        }
        if (graphics_.waterSize() != hydrology_.size())
            recreateWaterMap();
    }

    bool VulkanRenderer::draw(const Camera &camera, const PlanetConfig &config, const std::filesystem::path &capture)
    {
        if (SDL_GetWindowFlags(window_) & SDL_WINDOW_MINIMIZED)
            return false;
        const auto cpuBegin = SDL_GetPerformanceCounter();
        const double cpuScale = 1000.0 / double(SDL_GetPerformanceFrequency());
        if (resizePending_)
        {
            if (!createSwapchain())
                return false;
            resizePending_ = false;
        }
        ensureDetailedPipeline();
        check(vkWaitForFences(device_, 1, &frameFence_, VK_TRUE, UINT64_MAX), "Wait for frame");
        const auto cpuAfterFence = SDL_GetPerformanceCounter();
        cpuTimings_.waitMs = double(cpuAfterFence - cpuBegin) * cpuScale;
        if (waterOcclusionPending_)
        {
            std::uint64_t samples = 0;
            const auto result = vkGetQueryPoolResults(device_, waterOcclusionQuery_, 0, 1, sizeof(samples), &samples,
                                                      sizeof(samples), VK_QUERY_RESULT_64_BIT);
            if (result == VK_SUCCESS)
            {
                waterWasVisible_ = samples != 0;
                waterOcclusionKnown_ = true;
            }
            else if (result != VK_NOT_READY)
                check(result, "Read water visibility");
            waterOcclusionPending_ = false;
        }
        if (!mask_.water)
            waterOcclusionKnown_ = false;
        if (graphicsDirty_)
            applyGraphicsResources();
        if (timestampsPending_ && timestamps_)
        {
            std::uint64_t stamps[6]{};
            const auto timed = vkGetQueryPoolResults(device_, timestamps_, 0, 6, sizeof(stamps), stamps, sizeof(std::uint64_t), VK_QUERY_RESULT_64_BIT);
            if (timed == VK_SUCCESS)
            {
                const double scale = double(timestampPeriod_) * 1e-6;
                gpuTimings_.shadowMs = double(stamps[1] - stamps[0]) * scale;
                gpuTimings_.terrainMs = double(stamps[2] - stamps[1]) * scale;
                gpuTimings_.foliageMs = double(stamps[3] - stamps[2]) * scale;
                gpuTimings_.skyMs = double(stamps[4] - stamps[3]) * scale;
                gpuTimings_.postMs = double(stamps[5] - stamps[4]) * scale;
                gpuTimings_.totalMs = double(stamps[5] - stamps[0]) * scale;
                timestampsPending_ = false;
            }
            else if (timed != VK_NOT_READY)
                check(timed, "Read GPU timer");
        }
        uploadTerrain();
        std::uint32_t index = 0;
        const auto cpuAcquireBegin = SDL_GetPerformanceCounter();
        const auto acquired = vkAcquireNextImageKHR(device_, swapchain_, UINT64_MAX, acquireSemaphore_, VK_NULL_HANDLE, &index);
        cpuTimings_.acquireMs = double(SDL_GetPerformanceCounter() - cpuAcquireBegin) * cpuScale;
        if (acquired == VK_ERROR_OUT_OF_DATE_KHR)
        {
            resizePending_ = true;
            return false;
        }
        if (acquired != VK_SUBOPTIMAL_KHR)
            check(acquired, "Acquire image");
        if (!capture.empty())
        {
            if (!captureSupported_)
                throw std::runtime_error("Surface does not support screenshot readback");
            capture_ = createBuffer(VkDeviceSize(extent_.width) * extent_.height * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, true);
        }
        check(vkResetCommandBuffer(commandBuffer_, 0), "Reset commands");
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        check(vkBeginCommandBuffer(commandBuffer_, &begin), "Begin commands");
        vkCmdResetQueryPool(commandBuffer_, waterOcclusionQuery_, 0, 1);
        const double weatherTime = double(SDL_GetTicks()) / 1000.0;
        updateCloudCover(commandBuffer_, config, weatherTime);
        const auto celestial = evaluateSystem(config, universeSeconds_, moonConfig_, system_);
        const glm::vec3 sunDir = glm::normalize(glm::vec3(celestial.sunDirection));
        if (lumPending_ && lumReadback_.mapped)
        {
            check(vmaInvalidateAllocation(allocator_, lumReadback_.allocation, 0, VK_WHOLE_SIZE), "Read luminance");
            const auto *logs = static_cast<const float *>(lumReadback_.mapped);
            double sum = 0.0;
            int samples = 0;
            for (std::uint32_t i = 0; i < kLumWidth * kLumHeight; ++i)
            {
                if (std::isfinite(logs[i]))
                {
                    sum += logs[i];
                    ++samples;
                }
            }
            if (samples > 0)
            {
                const float average = std::exp2(float(sum / samples));
                const glm::vec3 localUp = glm::vec3(glm::normalize(camera.position));
                const float sunElev = glm::dot(localUp, sunDir);
                const float night = glm::smoothstep(0.04f, -0.16f, sunElev);
                const bool underground = glm::length(camera.position) + 1.0 < glm::length(surfacePosition(camera.position, config));
                const float hi = underground ? 4.2f : glm::mix(0.95f, 0.40f, night);
                const float lo = underground ? 0.30f : glm::mix(0.18f, 0.14f, night);
                const float key = glm::mix(0.16f, 0.10f, night);
                const float target = std::clamp(key / std::max(average, 1e-5f), lo, hi) * float(std::pow(2.0, camera.exposureEv));
                const double now = double(SDL_GetTicks()) / 1000.0;
                const double dt = exposureStamp_ < 0.0 ? 0.25 : std::clamp(now - exposureStamp_, 0.0, 0.25);
                exposureStamp_ = now;
                const float tau = target > adaptedExposure_ ? 0.70f : 0.90f;
                const float blend = float(1.0 - std::exp(-dt / double(tau)));
                const float adapted = std::log2(std::max(adaptedExposure_, 1e-4f));
                adaptedExposure_ = std::exp2(glm::mix(adapted, std::log2(std::max(target, 1e-4f)), blend));
            }
            lumPending_ = false;
        }
        const float aspect = float(extent_.width) / float(std::max(extent_.height, 1u));
        if (mask_.fixedExposure > 0)
            adaptedExposure_ = mask_.fixedExposure;
        const double cameraTurn = std::abs(glm::dot(glm::normalize(camera.orientation), glm::normalize(prevCameraOrientation_)));
        const bool cameraStable = glm::length(camera.position - prevCameraPosition_) < 0.05 && cameraTurn > 0.999999 && std::abs(camera.focalLengthMm - prevCameraFocalLengthMm_) < 0.01;
        const float jitterTexel = mask_.temporal && renderStage_ <= 4 && cameraStable ? 0.40f : 0.0f;
        const glm::vec2 ndcJitter((halton(taaFrame_, 2) - 0.5f) * 2.0f * jitterTexel / float(extent_.width),
                                  (halton(taaFrame_, 3) - 0.5f) * 2.0f * jitterTexel / float(std::max(extent_.height, 1u)));
        taaFrame_ = taaFrame_ % 16 + 1;
        frameVP_ = camera.viewProjection(aspect, config, ndcJitter);

        if (timestamps_)
        {
            vkCmdResetQueryPool(commandBuffer_, timestamps_, 0, 6);
            vkCmdWriteTimestamp2(commandBuffer_, VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT, timestamps_, 0);
        }
        updateCharacterBones();
        if (mask_.sunShadows)
            renderShadowPass(camera, config, celestial);
        if (timestamps_)
        {
            vkCmdWriteTimestamp2(commandBuffer_, VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT, timestamps_, 1);
        }

        if (glm::length(textureOrigin_) < 1.0 || glm::length(camera.position - textureOrigin_) > 80000.0)
        {
            textureOrigin_ = camera.onMoon ? celestial.moonPosition : glm::normalize(camera.position) * config.radius;
        }
        const glm::dvec3 toMoon = celestial.moonPosition - camera.position;
        const double moonDist = std::max(glm::length(toMoon), 1.0);
        const glm::vec3 camFromAnchor = glm::vec3(camera.position - shadowAnchor_);
        const double camAlt = glm::length(camera.position) - config.radius;
        const glm::dvec3 bodyCenter = camera.onMoon ? celestial.moonPosition : glm::dvec3(0.0);
        const double bodyRadius = camera.onMoon ? celestial.moonRadius : config.radius;
        const glm::vec3 camOverRadius = glm::vec3((camera.position - bodyCenter) / bodyRadius);
        SceneLightingUBO ubo{};
        const glm::mat4 anchorShift = glm::translate(glm::mat4(1.0f), camFromAnchor);
        for (int cascade = 0; cascade < 3; ++cascade)
            ubo.cascadeVP[cascade] = cachedCascadeVP_[std::size_t(cascade)] * anchorShift;
        ubo.sunDirectionExposure = glm::vec4(sunDir, 1.0f);
        ubo.cascadeRadius = glm::vec4(cascadeRadius_[0], cascadeRadius_[1], cascadeRadius_[2], graphics_.cloudDetail());
        ubo.earthCenterRadius = glm::vec4(camOverRadius, float(camAlt));
        ubo.moonDirectionDistance = glm::vec4(glm::vec3(toMoon / moonDist), float(moonDist));
        ubo.fogAnchor = glm::vec4(glm::vec3(camera.position - textureOrigin_), graphics_.fogDensity());
        const float fireTime = float(weatherTime);
        int fireCount = 0;
        if (!camera.onMoon)
        {
            for (int i = 0; i < kLocalLights; ++i)
            {
                if (glm::length(camps_[i].light) < 1.0)
                    continue;
                const float flicker = 0.82f + 0.18f * std::sin(fireTime * 14.0f + float(i) * 2.1f) + 0.08f * std::sin(fireTime * 31.0f + float(i));
                auto &light = ubo.locals[fireCount];
                light.positionRadius = glm::vec4(cameraRelative(camps_[i].light, camera.position), kLocalRadius);
                light.colorLayer = glm::vec4(glm::vec3(1.0f, 0.42f, 0.12f) * (7.5f * flicker), float(i * kLocalFaces));
                for (int face = 0; face < kLocalFaces; ++face)
                    light.faceVP[face] = localFaceVP_[face];
                ++fireCount;
            }
        }
        ubo.localCount = glm::vec4(float(fireCount), graphics_.filteredShadows() ? 1.0f : 0.0f,
                                   0.9f / float(std::max(shadowMapSize_, 1u)), float(hydroClock_ < 0.0 ? 0.0 : hydroClock_));
        if (mask_.water)
            updateHydrology(camera, config);
        const bool waterSheet = mask_.water && hydroReady_ && camera.altitude(config) < 6000.0;
        ubo.hydro = waterSheet ? glm::vec4(hydroCenter_, float(hydrology_.cellMeters()), float(hydrology_.size())) : glm::vec4(0.0f);
        ubo.material = glm::vec4(graphics_.materialQuality(), float(subsystemSeed(config.seed, WorldSubsystem::Rocks) & 1023u) * 0.017f,
                                 float(config.seed & 65535u), float(config.seed >> 16));
        std::memcpy(sceneUniforms_.mapped, &ubo, sizeof(ubo));
        check(vmaFlushAllocation(allocator_, sceneUniforms_.allocation, 0, sizeof(ubo)), "Flush scene lighting UBO");
        if (mask_.water || waterLayout_ == VK_IMAGE_LAYOUT_UNDEFINED)
            uploadHydrology();
        if (mask_.localShadows)
            renderLocalShadows(camera, config);
        imageBarrier(commandBuffer_, images_[index], VK_IMAGE_ASPECT_COLOR_BIT,
                     imageInitialized_[index] ? VK_IMAGE_LAYOUT_PRESENT_SRC_KHR : VK_IMAGE_LAYOUT_UNDEFINED,
                     VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, 0,
                     VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
        imageBarrier(commandBuffer_, hdrColor_.handle, VK_IMAGE_ASPECT_COLOR_BIT,
                     hdrReady_ ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
                     VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                     hdrReady_ ? VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT : VK_PIPELINE_STAGE_2_NONE,
                     hdrReady_ ? VK_ACCESS_2_SHADER_SAMPLED_READ_BIT : 0,
                     VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
        imageBarrier(commandBuffer_, depth_, VK_IMAGE_ASPECT_DEPTH_BIT,
                     depthInitialized_ ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
                     VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                     depthInitialized_ ? VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT : VK_PIPELINE_STAGE_2_NONE,
                     depthInitialized_ ? VK_ACCESS_2_SHADER_SAMPLED_READ_BIT : 0,
                     VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                     VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
        VkRenderingAttachmentInfo color{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        color.imageView = hdrColor_.view;
        color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        color.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        const bool surfaceSky = camera.altitude(config) < 15000.0;
        glm::vec3 sky(0.055f, 0.12f, 0.21f);
        if (surfaceSky)
        {
            const auto overhead = sampleAtmosphere(config, camera.position, weatherTime, AtmosphereLod::Regional);
            sky = glm::mix(sky, glm::vec3(0.015f, 0.016f, 0.018f), float(overhead.cloudWater) * 0.88f);
        }
        color.clearValue.color = surfaceSky ? VkClearColorValue{{sky.x, sky.y, sky.z, 1}} : VkClearColorValue{{0.0015f, 0.0025f, 0.006f, 1}};
        VkRenderingAttachmentInfo depth{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        depth.imageView = depthView_;
        depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        depth.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        depth.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        depth.clearValue.depthStencil = {0, 0};
        VkRenderingInfo render{VK_STRUCTURE_TYPE_RENDERING_INFO};
        render.renderArea = {{0, 0}, extent_};
        render.layerCount = 1;
        render.colorAttachmentCount = 1;
        render.pColorAttachments = &color;
        render.pDepthAttachment = &depth;
        vkCmdBeginRendering(commandBuffer_, &render);
        VkViewport viewport{0, 0, float(extent_.width), float(extent_.height), 0, 1};
        VkRect2D scissor{{0, 0}, extent_};
        vkCmdSetViewport(commandBuffer_, 0, 1, &viewport);
        vkCmdSetScissor(commandBuffer_, 0, 1, &scissor);
        vkCmdBindPipeline(commandBuffer_, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_);
        vkCmdBindDescriptorSets(commandBuffer_, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_, 0, 1, &cloudSet_, 0, nullptr);
        VkDeviceSize offset = 0;
        PushConstants push{};
        push.viewProjection = frameVP_;
        push.sunDirection = glm::vec4(glm::vec3(celestial.sunDirection), float(renderStage_));
        drawRocks(camera, config);
        const bool orbitalTerrain = !camera.onMoon && camAlt > 45000.0 && renderStage_ <= 4 && orbitPipeline_;
        if (mask_.terrain)
        {
            const ViewFrustum terrainFrustum(frameVP_);
            const double cameraRadius = glm::length(camera.position);
            std::vector<ChunkKey> visibleTerrain;
            visibleTerrain.reserve(activeTerrain_.size());
            for (const auto key : activeTerrain_)
            {
                const auto &chunk = terrainChunks_.at(key);
                if (chunk.boundsRadius > 0.0f)
                {
                    const glm::dvec3 worldCenter = chunk.origin + glm::dvec3(chunk.boundsCenter);
                    const bool behindPlanet = cameraRadius > config.radius * 1.02 && glm::dot(worldCenter, camera.position) + double(chunk.boundsRadius) * cameraRadius < config.radius * config.radius;
                    if (behindPlanet || !terrainFrustum.containsSphere(cameraRelative(worldCenter, camera.position), chunk.boundsRadius))
                        continue;
                }
                visibleTerrain.push_back(key);
            }
            std::sort(visibleTerrain.begin(), visibleTerrain.end(), [&](const ChunkKey &a, const ChunkKey &b)
                      {
            const auto& ca = terrainChunks_.at(a);
            const auto& cb = terrainChunks_.at(b);
            const auto da = ca.origin + glm::dvec3(ca.boundsCenter) - camera.position;
            const auto db = cb.origin + glm::dvec3(cb.boundsCenter) - camera.position;
            return glm::dot(da, da) < glm::dot(db, db); });
            const bool wireActive = renderStage_ == 8 && wirePipeline_;
            const VkPipeline baseTerrainPipeline = wireActive ? wirePipeline_ : orbitalTerrain ? orbitPipeline_ : pipeline_;
            const bool detailedTerrain = pbrTerrain() && detailedPipeline_ && renderStage_ <= 4 && !wireActive && !orbitalTerrain;
            auto drawTerrainChunk = [&](const ChunkKey &key)
            {
                const auto &chunk = terrainChunks_.at(key);
                vkCmdBindVertexBuffers(commandBuffer_, 0, 1, &chunk.vertices.handle, &offset);
                vkCmdBindIndexBuffer(commandBuffer_, chunk.indices.handle, 0, VK_INDEX_TYPE_UINT32);
                push.patchRelative = glm::vec4(cameraRelative(chunk.origin, camera.position), lodDebug_ ? float(key.tile.level + 1) : 0.0f);
                push.patchDirection = glm::vec4(glm::vec3(chunk.origin - textureOrigin_), float(config.radius));
                vkCmdPushConstants(commandBuffer_, pipelineLayout_, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(push), &push);
                vkCmdDrawIndexed(commandBuffer_, chunk.indexCount, 1, 0, 0, 0);
            };
            if (!detailedTerrain)
            {
                vkCmdBindPipeline(commandBuffer_, VK_PIPELINE_BIND_POINT_GRAPHICS, baseTerrainPipeline);
                for (const auto key : visibleTerrain)
                    drawTerrainChunk(key);
            }
            else
            {
                std::size_t nearChunks = 0;
                for (; nearChunks < visibleTerrain.size(); ++nearChunks)
                {
                    const auto &chunk = terrainChunks_.at(visibleTerrain[nearChunks]);
                    const glm::dvec3 delta = chunk.origin + glm::dvec3(chunk.boundsCenter) - camera.position;
                    if (glm::length(delta) > pbrTerrainRadius_)
                        break;
                }
                terrainStats_.detailedDraws = nearChunks;
                if (nearChunks > 0)
                {
                    vkCmdBindPipeline(commandBuffer_, VK_PIPELINE_BIND_POINT_GRAPHICS, detailedPipeline_);
                    for (std::size_t i = 0; i < nearChunks; ++i)
                        drawTerrainChunk(visibleTerrain[i]);
                }
                if (nearChunks < visibleTerrain.size())
                {
                    vkCmdBindPipeline(commandBuffer_, VK_PIPELINE_BIND_POINT_GRAPHICS, baseTerrainPipeline);
                    for (std::size_t i = nearChunks; i < visibleTerrain.size(); ++i)
                        drawTerrainChunk(visibleTerrain[i]);
                }
            }
        }
        if (moonVertices_.handle && moonIndices_.handle && (camera.onMoon || camAlt > 25000.0))
        {
            vkCmdBindPipeline(commandBuffer_, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_);
            vkCmdBindVertexBuffers(commandBuffer_, 0, 1, &moonVertices_.handle, &offset);
            vkCmdBindIndexBuffer(commandBuffer_, moonIndices_.handle, 0, VK_INDEX_TYPE_UINT32);
            for (const auto &patch : moonPatches_)
            {
                const glm::dvec3 patchWorld = celestial.moonPosition + patch.origin;
                push.patchRelative = glm::vec4(cameraRelative(patchWorld, camera.position), 0.0f);
                push.patchDirection = glm::vec4(glm::vec3(patchWorld - textureOrigin_), float(celestial.moonRadius));
                vkCmdPushConstants(commandBuffer_, pipelineLayout_, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(push), &push);
                vkCmdDrawIndexed(commandBuffer_, patch.indexCount, 1, patch.firstIndex, 0, 0);
            }
        }
        if (timestamps_)
            vkCmdWriteTimestamp2(commandBuffer_, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, timestamps_, 2);
        drawFoliage(camera, config);
        if (mask_.character)
            drawCharacter(camera, config, false);
        if (mask_.camp)
            drawCampMeshes(frameVP_, camera.position, true);
        if (timestamps_)
            vkCmdWriteTimestamp2(commandBuffer_, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, timestamps_, 3);
        if (mask_.sky && skyPipeline_)
        {
            struct SkyPush
            {
                glm::mat4 invViewProjection;
                glm::vec4 planetCenter;
                glm::vec4 light;
                glm::vec4 moon;
                glm::vec4 companion;
            };
            static_assert(sizeof(SkyPush) == sizeof(glm::mat4) + sizeof(glm::vec4) * 4);
            const glm::dvec3 up = glm::normalize(camera.position);
            const glm::dvec3 toCompanion = celestial.companionPosition - camera.position;
            const double companionSkyDist = std::max(glm::length(toCompanion), 1.0);
            const double companionAngular = std::asin(std::clamp((celestial.companionRadius + 6000.0) / companionSkyDist, 0.0, 1.0));
            SkyPush skyPush{};
            skyPush.invViewProjection = glm::inverse(frameVP_);
            skyPush.planetCenter = glm::vec4(glm::vec3(up), float(camAlt));
            skyPush.light = glm::vec4(glm::vec3(celestial.sunDirection), float(config.radius));
            skyPush.moon = glm::vec4(glm::vec3(toMoon / moonDist), float(moonDist));
            skyPush.companion = glm::vec4(glm::vec3(toCompanion / companionSkyDist), float(companionAngular));
            vkCmdBindPipeline(commandBuffer_, VK_PIPELINE_BIND_POINT_GRAPHICS, skyPipeline_);
            vkCmdBindDescriptorSets(commandBuffer_, VK_PIPELINE_BIND_POINT_GRAPHICS, skyPipelineLayout_, 0, 1, &cloudSet_, 0, nullptr);
            vkCmdPushConstants(commandBuffer_, skyPipelineLayout_, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(skyPush), &skyPush);
            vkCmdDraw(commandBuffer_, 3, 1, 0, 0);
            const double companionDist = std::max(glm::length(celestial.companionPosition - camera.position), 1.0);
            if (companionPipeline_ && companionVertices_.handle && companionIndices_.handle && companionDist > celestial.companionRadius + 8000.0)
            {
                vkCmdBindPipeline(commandBuffer_, VK_PIPELINE_BIND_POINT_GRAPHICS, companionPipeline_);
                vkCmdBindDescriptorSets(commandBuffer_, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_, 0, 1, &cloudSet_, 0, nullptr);
                vkCmdBindVertexBuffers(commandBuffer_, 0, 1, &companionVertices_.handle, &offset);
                vkCmdBindIndexBuffer(commandBuffer_, companionIndices_.handle, 0, VK_INDEX_TYPE_UINT32);
                push.spin = glm::vec4(celestial.companionRotation);
                for (const auto &patch : companionPatches_)
                {
                    const glm::dvec3 patchWorld = celestial.companionPosition + rotateBody(celestial.companionRotation, patch.origin);
                    push.patchRelative = glm::vec4(cameraRelative(patchWorld, camera.position), 0.0f);
                    push.patchDirection = glm::vec4(glm::vec3(patchWorld - textureOrigin_), float(celestial.companionRadius));
                    vkCmdPushConstants(commandBuffer_, pipelineLayout_, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(push), &push);
                    vkCmdDrawIndexed(commandBuffer_, patch.indexCount, 1, patch.firstIndex, 0, 0);
                }
                push.spin = glm::vec4(0.0f);
            }
            skyPush.planetCenter.w = -std::abs(float(camAlt)) - 1.0f;
            vkCmdBindPipeline(commandBuffer_, VK_PIPELINE_BIND_POINT_GRAPHICS, skyPipeline_);
            vkCmdBindDescriptorSets(commandBuffer_, VK_PIPELINE_BIND_POINT_GRAPHICS, skyPipelineLayout_, 0, 1, &cloudSet_, 0, nullptr);
            vkCmdPushConstants(commandBuffer_, skyPipelineLayout_, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(skyPush), &skyPush);
            vkCmdDraw(commandBuffer_, 3, 1, 0, 0);
        }
        if (mask_.water && waterIndexCount_ > 0)
        {
            vkCmdEndRendering(commandBuffer_);
            renderWaterReflection(camera, config, celestial);
            render_detail::WaterViewUniforms waterView{};
            waterView.viewProjection = frameVP_;
            waterView.invViewProjection = glm::inverse(frameVP_);
            waterView.reflectionViewProjection = waterReflectionVP_;
            waterView.reflectionPlane = waterReflectionPlane_;
            waterView.reflectionSettings = glm::vec4(waterReflectionActive_ ? 1.0f : 0.0f,
                                                     mask_.waterReflectionOnly ? 1.0f : 0.0f, 0.0f, 0.0f);
            if (!capture.empty())
                spdlog::info("Water reflection: {} | eye above plane {:.3f} m",
                             waterReflectionActive_ ? "active" : "sky fallback", waterReflectionPlane_.w);
            std::memcpy(waterViewUniforms_.mapped, &waterView, sizeof(waterView));
            check(vmaFlushAllocation(allocator_, waterViewUniforms_.allocation, 0, sizeof(waterView)), "Flush water view uniforms");
            imageBarrier(commandBuffer_, hdrColor_.handle, VK_IMAGE_ASPECT_COLOR_BIT,
                         VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                         VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                         VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
            imageBarrier(commandBuffer_, waterSceneColor_.handle, VK_IMAGE_ASPECT_COLOR_BIT,
                         waterSceneDepthReady_ ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
                         VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                         waterSceneDepthReady_ ? VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT : VK_PIPELINE_STAGE_2_NONE,
                         waterSceneDepthReady_ ? VK_ACCESS_2_SHADER_SAMPLED_READ_BIT : 0,
                         VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
            VkImageCopy colorCopy{};
            colorCopy.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            colorCopy.dstSubresource = colorCopy.srcSubresource;
            colorCopy.extent = {extent_.width, extent_.height, 1};
            vkCmdCopyImage(commandBuffer_, hdrColor_.handle, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                           waterSceneColor_.handle, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &colorCopy);
            imageBarrier(commandBuffer_, hdrColor_.handle, VK_IMAGE_ASPECT_COLOR_BIT,
                         VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                         VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT,
                         VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                         VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
            imageBarrier(commandBuffer_, waterSceneColor_.handle, VK_IMAGE_ASPECT_COLOR_BIT,
                         VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                         VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                         VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
            imageBarrier(commandBuffer_, depth_, VK_IMAGE_ASPECT_DEPTH_BIT,
                         VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                         VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                         VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                         VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
            imageBarrier(commandBuffer_, waterSceneDepth_.handle, VK_IMAGE_ASPECT_DEPTH_BIT,
                         waterSceneDepthReady_ ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
                         VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                         waterSceneDepthReady_ ? VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT : VK_PIPELINE_STAGE_2_NONE,
                         waterSceneDepthReady_ ? VK_ACCESS_2_SHADER_SAMPLED_READ_BIT : 0,
                         VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
            VkImageCopy copy{};
            copy.srcSubresource = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 0, 1};
            copy.dstSubresource = copy.srcSubresource;
            copy.extent = {extent_.width, extent_.height, 1};
            vkCmdCopyImage(commandBuffer_, depth_, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                           waterSceneDepth_.handle, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
            imageBarrier(commandBuffer_, depth_, VK_IMAGE_ASPECT_DEPTH_BIT,
                         VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                         VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT,
                         VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                         VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
            imageBarrier(commandBuffer_, waterSceneDepth_.handle, VK_IMAGE_ASPECT_DEPTH_BIT,
                         VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                         VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                         VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
            waterSceneDepthReady_ = true;
            color.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
            depth.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
            vkCmdBeginRendering(commandBuffer_, &render);
            vkCmdSetViewport(commandBuffer_, 0, 1, &viewport);
            vkCmdSetScissor(commandBuffer_, 0, 1, &scissor);
            vkCmdBeginQuery(commandBuffer_, waterOcclusionQuery_, 0, 0);
            drawWater(camera);
            vkCmdEndQuery(commandBuffer_, waterOcclusionQuery_, 0);
            waterOcclusionPending_ = true;
            waterQueryPosition_ = camera.position;
            waterQueryOrientation_ = camera.orientation;
            waterQueryFocalMm_ = camera.focalLengthMm;
        }
        vkCmdEndRendering(commandBuffer_);
        if (timestamps_)
            vkCmdWriteTimestamp2(commandBuffer_, VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT, timestamps_, 4);
        renderPost(index, camera);
        if (timestamps_)
            vkCmdWriteTimestamp2(commandBuffer_, VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT, timestamps_, 5);
        if (visorOverlay_ && !visorFrame_.draws.empty())
        {
            imageBarrier(commandBuffer_, images_[index], VK_IMAGE_ASPECT_COLOR_BIT,
                         VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                         VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                         VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                         VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
            visorOverlay_->record(commandBuffer_, imageViews_[index], extent_, visorFrame_);
        }
        hdrReady_ = true;
        if (!capture.empty())
        {
            imageBarrier(commandBuffer_, images_[index], VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                         VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                         VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
            VkBufferImageCopy copy{};
            copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            copy.imageExtent = {extent_.width, extent_.height, 1};
            vkCmdCopyImageToBuffer(commandBuffer_, images_[index], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, capture_.handle, 1, &copy);
            VkMemoryBarrier2 host{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
            host.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
            host.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
            host.dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT;
            host.dstAccessMask = VK_ACCESS_2_HOST_READ_BIT;
            VkDependencyInfo dependency{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
            dependency.memoryBarrierCount = 1;
            dependency.pMemoryBarriers = &host;
            vkCmdPipelineBarrier2(commandBuffer_, &dependency);
        }
        imageBarrier(commandBuffer_, images_[index], VK_IMAGE_ASPECT_COLOR_BIT,
                     capture.empty() ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                     VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                     capture.empty() ? VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT : VK_PIPELINE_STAGE_2_COPY_BIT,
                     capture.empty() ? VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT : VK_ACCESS_2_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_2_NONE, 0);
        check(vkEndCommandBuffer(commandBuffer_), "End commands");
        VkSemaphoreSubmitInfo wait{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
        wait.semaphore = acquireSemaphore_;
        wait.stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
        VkSemaphoreSubmitInfo signal{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
        signal.semaphore = presentSemaphores_[index];
        signal.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        VkCommandBufferSubmitInfo command{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO};
        command.commandBuffer = commandBuffer_;
        VkSubmitInfo2 submit{VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
        submit.waitSemaphoreInfoCount = 1;
        submit.pWaitSemaphoreInfos = &wait;
        submit.commandBufferInfoCount = 1;
        submit.pCommandBufferInfos = &command;
        submit.signalSemaphoreInfoCount = 1;
        submit.pSignalSemaphoreInfos = &signal;
        check(vkResetFences(device_, 1, &frameFence_), "Reset frame fence");
        if (std::getenv("FITS_TRACE_SUBMIT"))
        {
            const auto& ts = terrainStats_;
            spdlog::info("SUBMIT: activeChunks={} tris={} detailedDraws={} maxLevel={} volChunks={} | terrainPipeline={} detailedPipeline={} orbitPipeline={} pbrOn={}",
                ts.activeChunks, ts.triangles, ts.detailedDraws, ts.maxLevel, ts.volumeChunks,
                pipeline_ ? "set" : "null", detailedPipeline_ ? "set" : "null",
                orbitPipeline_ ? "set" : "null", pbrTerrain());
        }
        // Forced log flush to disk before any GPU submit (per test protocol), so a
        // crash can never lose the diagnostic frame that preceded it.
        spdlog::apply_all([](std::shared_ptr<spdlog::logger> l) { if (l) l->flush(); });
        // Hard pre-submit gate: if the run demands strict isolation, refuse to send
        // commands to the GPU unless the frame matches exactly one cave volume chunk
        // with exactly one detailed draw. Stops BEFORE vkQueueSubmit on mismatch.
        if (const char* gate = std::getenv("FITS_PRE_SUBMIT_GATE"))
        {
            if (*gate != '0' && *gate != '\0')
            {
                const auto& g = terrainStats_;
                const bool oneChunk = g.activeChunks == 1 && g.volumeChunks == 1;
                const bool oneDetailedDraw = g.detailedDraws == 1;
                const bool detailedBound = detailedPipeline_ != VK_NULL_HANDLE && pbrTerrain();
                const bool ok = oneChunk && oneDetailedDraw && detailedBound;
                spdlog::info("PRE-SUBMIT GATE: chunks={} volume={} detailedDraws={} detailedPipeline={} tris={} -> {}",
                    g.activeChunks, g.volumeChunks, g.detailedDraws, detailedPipeline_ ? "set" : "null",
                    g.triangles, ok ? "ALLOW" : "ABORT (before GPU)");
                if (!ok)
                    throw std::runtime_error("PRE-SUBMIT GATE aborted before vkQueueSubmit: expected exactly "
                        "1 cave chunk / 1 detailed draw, got " + std::to_string(g.activeChunks) + " chunks, " +
                        std::to_string(g.detailedDraws) + " detailed draws");
            }
        }
        cpuTimings_.prepareMs = double(SDL_GetPerformanceCounter() - cpuAfterFence) * cpuScale - cpuTimings_.acquireMs;
        const VkResult submitResult = vkQueueSubmit2(queue_, 1, &submit, frameFence_);
        if (submitResult == VK_ERROR_DEVICE_LOST) {
            logDeviceLossDiagnosis(device_);
            throw std::runtime_error("Submit frame failed: VK_ERROR_DEVICE_LOST (driver reset; see diagnosis above)");
        }
        check(submitResult, "Submit frame");
        timestampsPending_ = timestamps_ != VK_NULL_HANDLE;
        imageInitialized_[index] = true;
        depthInitialized_ = true;
        VkPresentInfoKHR present{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
        present.waitSemaphoreCount = 1;
        present.pWaitSemaphores = &presentSemaphores_[index];
        present.swapchainCount = 1;
        present.pSwapchains = &swapchain_;
        present.pImageIndices = &index;
        const auto cpuPresentBegin = SDL_GetPerformanceCounter();
        const auto result = vkQueuePresentKHR(queue_, &present);
        cpuTimings_.presentMs = double(SDL_GetPerformanceCounter() - cpuPresentBegin) * cpuScale;
        if (result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_SUBOPTIMAL_KHR)
            resizePending_ = true;
        else
            check(result, "Present frame");
        resizePending_ = resizePending_ || acquired == VK_SUBOPTIMAL_KHR;
        if (!capture.empty())
        {
            check(vkWaitForFences(device_, 1, &frameFence_, VK_TRUE, UINT64_MAX), "Wait for screenshot");
            saveCapture(capture);
            destroyBuffer(capture_);
        }
        return true;
    }

    void VulkanRenderer::setVisorFrame(VisorFrame frame) { visorFrame_ = std::move(frame); }

    void VulkanRenderer::cleanup() noexcept
    {
        if (device_)
        {
            vkDeviceWaitIdle(device_);
            destroySwapchain();
            destroyHiZ();
            destroyBuffer(capture_);
            destroyBuffer(foliageInstances_);
            destroyBuffer(rockVertices_);
            destroyBuffer(rockIndices_);
            destroyBuffer(foliageDrawInstances_);
            destroyBuffer(foliageReflectionInstances_);
            destroyBuffer(shadowDrawInstances_);
            destroyBuffer(treeIndices_);
            destroyBuffer(treeVertices_);
            destroyBuffer(moonIndices_);
            destroyBuffer(moonVertices_);
            destroyBuffer(companionIndices_);
            destroyBuffer(companionVertices_);
            destroyBuffer(grassMesh_);
            destroyBuffer(grassIndices_);
            destroyImage(grassAlbedo_);
            if (grassSampler_)
                vkDestroySampler(device_, grassSampler_, nullptr);
            grassSampler_ = VK_NULL_HANDLE;
            destroyBuffer(sceneUniforms_);
            destroyBuffer(characterBoneUbo_);
            for (auto &cm : characterMeshes_)
            {
                destroyBuffer(cm.indices);
                destroyBuffer(cm.vertices);
            }
            character_.reset();
            destroyImage(barkArray_);
            destroyImage(leafArray_);
            destroyImage(treeImpostorAlbedo_);
            destroyImage(treeImpostorNormals_);
            destroyImage(terrainAlbedoRough_);
            destroyImage(terrainNormalHeightAo_);
            destroyImage(cloudCover_);
            destroyImage(waterMap_);
            destroyBuffer(waterStaging_);
            destroyBuffer(waterVertices_);
            destroyBuffer(waterIndices_);
            if (waterSampler_)
                vkDestroySampler(device_, waterSampler_, nullptr);
            waterSampler_ = VK_NULL_HANDLE;
            for (auto &view : shadowLayerViews_)
            {
                if (view)
                    vkDestroyImageView(device_, view, nullptr);
                view = VK_NULL_HANDLE;
            }
            for (auto view : localFaces_)
            {
                if (view)
                    vkDestroyImageView(device_, view, nullptr);
            }
            for (auto view : localBakeFaces_)
            {
                if (view)
                    vkDestroyImageView(device_, view, nullptr);
            }
            localFaces_.fill(VK_NULL_HANDLE);
            localBakeFaces_.fill(VK_NULL_HANDLE);
            destroyImage(localShadow_);
            destroyImage(localShadowBake_);
            if (localShadowSampler_)
                vkDestroySampler(device_, localShadowSampler_, nullptr);
            localShadowSampler_ = VK_NULL_HANDLE;
            destroyImage(campAlbedo_);
            if (campSampler_)
                vkDestroySampler(device_, campSampler_, nullptr);
            campSampler_ = VK_NULL_HANDLE;
            destroyBuffer(campVertices_);
            destroyBuffer(campIndices_);
            destroyBuffer(flameVertices_);
            destroyBuffer(flameIndices_);
            if (campPipeline_)
                vkDestroyPipeline(device_, campPipeline_, nullptr);
            if (flamePipeline_)
                vkDestroyPipeline(device_, flamePipeline_, nullptr);
            if (shadowCampPipeline_)
                vkDestroyPipeline(device_, shadowCampPipeline_, nullptr);
            campPipeline_ = flamePipeline_ = shadowCampPipeline_ = VK_NULL_HANDLE;
            if (campLayout_)
                vkDestroyPipelineLayout(device_, campLayout_, nullptr);
            if (flameLayout_)
                vkDestroyPipelineLayout(device_, flameLayout_, nullptr);
            campLayout_ = flameLayout_ = VK_NULL_HANDLE;
            destroyImage(shadowMap_);
            destroyBuffer(cloudStaging_);
            if (terrainSampler_)
                vkDestroySampler(device_, terrainSampler_, nullptr);
            terrainSampler_ = VK_NULL_HANDLE;
            if (shadowSampler_)
                vkDestroySampler(device_, shadowSampler_, nullptr);
            shadowSampler_ = VK_NULL_HANDLE;
            if (cloudSampler_)
                vkDestroySampler(device_, cloudSampler_, nullptr);
            cloudSampler_ = VK_NULL_HANDLE;
            if (cloudPool_)
                vkDestroyDescriptorPool(device_, cloudPool_, nullptr);
            cloudPool_ = VK_NULL_HANDLE;
            cloudSet_ = VK_NULL_HANDLE;
            for (auto &[key, chunk] : terrainChunks_)
            {
                destroyBuffer(chunk.indices);
                destroyBuffer(chunk.vertices);
            }
            terrainChunks_.clear();
            if (waterOcclusionQuery_)
                vkDestroyQueryPool(device_, waterOcclusionQuery_, nullptr);
            waterOcclusionQuery_ = VK_NULL_HANDLE;
            if (timestamps_)
                vkDestroyQueryPool(device_, timestamps_, nullptr);
            timestamps_ = VK_NULL_HANDLE;
            if (foliageSampler_)
                vkDestroySampler(device_, foliageSampler_, nullptr);
            foliageSampler_ = VK_NULL_HANDLE;
            if (foliagePool_)
                vkDestroyDescriptorPool(device_, foliagePool_, nullptr);
            foliagePool_ = VK_NULL_HANDLE;
            foliageSet_ = VK_NULL_HANDLE;
            if (foliagePipelineLayout_)
                vkDestroyPipelineLayout(device_, foliagePipelineLayout_, nullptr);
            foliagePipelineLayout_ = VK_NULL_HANDLE;
            if (grassPipelineLayout_)
                vkDestroyPipelineLayout(device_, grassPipelineLayout_, nullptr);
            grassPipelineLayout_ = VK_NULL_HANDLE;
            if (skyPipelineLayout_)
                vkDestroyPipelineLayout(device_, skyPipelineLayout_, nullptr);
            skyPipelineLayout_ = VK_NULL_HANDLE;
            if (characterPool_)
                vkDestroyDescriptorPool(device_, characterPool_, nullptr);
            characterPool_ = VK_NULL_HANDLE;
            characterSet_ = VK_NULL_HANDLE;
            if (characterPipelineLayout_)
                vkDestroyPipelineLayout(device_, characterPipelineLayout_, nullptr);
            characterPipelineLayout_ = VK_NULL_HANDLE;
            if (characterSetLayout_)
                vkDestroyDescriptorSetLayout(device_, characterSetLayout_, nullptr);
            characterSetLayout_ = VK_NULL_HANDLE;
            if (foliageSetLayout_)
                vkDestroyDescriptorSetLayout(device_, foliageSetLayout_, nullptr);
            foliageSetLayout_ = VK_NULL_HANDLE;
            if (pipelineLayout_)
                vkDestroyPipelineLayout(device_, pipelineLayout_, nullptr);
            if (cloudSetLayout_)
                vkDestroyDescriptorSetLayout(device_, cloudSetLayout_, nullptr);
            cloudSetLayout_ = VK_NULL_HANDLE;
            if (acquireSemaphore_)
                vkDestroySemaphore(device_, acquireSemaphore_, nullptr);
            if (frameFence_)
                vkDestroyFence(device_, frameFence_, nullptr);
            if (commandPool_)
                vkDestroyCommandPool(device_, commandPool_, nullptr);
            visorOverlay_.reset();
            if (allocator_)
                vmaDestroyAllocator(allocator_);
            vkDestroyDevice(device_, nullptr);
        }
        if (surface_)
            vkDestroySurfaceKHR(instance_, surface_, nullptr);
        if (messenger_)
            vkDestroyDebugUtilsMessengerEXT(instance_, messenger_, nullptr);
        if (instance_)
            vkDestroyInstance(instance_, nullptr);
    }

}
