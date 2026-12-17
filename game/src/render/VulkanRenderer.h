#pragma once

#include <volk.h>
#include <vk_mem_alloc.h>
#include "render/TerrainSnapshotPolicy.h"
#include "world/Atmosphere.h"
#include "world/Camera.h"
#include "world/Celestial.h"
#include "world/CharacterAssets.h"
#include "world/PhysicalCharacter.h"
#include "world/TerrainMaterial.h"
#include "world/TerrainStreaming.h"
#include "ui/VisorMenu.h"
#include "world/GraphicsSettings.h"
#include "world/GrassLibrary.h"
#include "world/Hydrology.h"
#include "world/TreeLibrary.h"
#include <array>
#include <future>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>

struct SDL_Window;

namespace fits
{

    struct VulkanDiagnostics
    {
        std::atomic_uint32_t errors{0};
        std::atomic_uint32_t warnings{0};
    };

    struct TerrainGpuStats
    {
        std::size_t activeChunks = 0;
        std::size_t residentChunks = 0;
        std::size_t pendingChunks = 0;
        std::size_t triangles = 0;
        std::size_t bytes = 0;
        std::size_t uploadedThisFrame = 0;
        std::size_t uploadedBytesThisFrame = 0;
        std::size_t volumeChunks = 0;
        std::size_t detailedDraws = 0;
        int maxLevel = 0;
        std::uint64_t revision = 0;
    };

    struct FoliageGpuStats
    {
        std::size_t trees = 0;
        std::size_t grass = 0;
        std::size_t submittedTrees = 0;
        std::size_t submittedGrass = 0;
        std::size_t submittedTreeTriangles = 0;
        std::array<std::size_t, 6> treesByLod{};
        std::size_t drawCalls = 0;
        std::size_t bytes = 0;
    };

    struct CpuFrameTimings
    {
        double waitMs = 0;
        double acquireMs = 0;
        double prepareMs = 0;
        double presentMs = 0;
    };

    struct GpuPassTimings
    {
        double shadowMs = 0;
        double skyMs = 0;
        double terrainMs = 0;
        double foliageMs = 0;
        double postMs = 0;
        double totalMs = -1;
    };

    struct RenderMask
    {
        bool temporal = true;
        float fixedExposure = 0;
        bool sunShadows = true;
        bool localShadows = true;
        bool terrain = true;
        bool rocks = true;
        bool water = true;
        bool waterReflectionOnly = false;
        bool trees = true;
        bool grass = true;
        bool sky = true;
        bool post = true;
        bool character = true;
        bool camp = true;
        bool forceSunShadows = false;
    };

    class VisorOverlay;

    class VulkanRenderer
    {
    public:
        VulkanRenderer(SDL_Window *window, std::shared_ptr<const TerrainSnapshot> terrain, VulkanDiagnostics &diagnostics, bool validation);
        ~VulkanRenderer();
        VulkanRenderer(const VulkanRenderer &) = delete;
        VulkanRenderer &operator=(const VulkanRenderer &) = delete;
        bool draw(const Camera &camera, const PlanetConfig &config, const std::filesystem::path &capture = {});
        void queueTerrain(std::shared_ptr<const TerrainSnapshot> terrain);
        const TerrainGpuStats &terrainStats() const { return terrainStats_; }
        // CPU-only predicate (no GPU). Exposed so tests can verify the exact
        // acceptance rules of queueTerrain without running a renderer.
        TerrainAcceptance terrainAcceptance(const TerrainSnapshot *incoming) const {
            if (!incoming) return { false, "null snapshot" };
            return acceptSnapshot(incoming->revision, terrainStats_.revision,
                pendingTerrain_ ? pendingTerrain_->revision : 0, pendingTerrain_ != nullptr,
                queuedTerrain_ ? queuedTerrain_->revision : 0, queuedTerrain_ != nullptr);
        }
        struct TerrainDiagnosticState
        {
            std::uint64_t statsRevision = 0;
            std::size_t activeChunks = 0;
            std::size_t residentChunks = 0;
            bool hasPending = false;
            std::uint64_t pendingRevision = 0;
            std::size_t pendingChunks = 0;
            bool hasQueued = false;
            std::uint64_t queuedRevision = 0;
            std::size_t queuedChunks = 0;
            std::size_t uploadBudget = 0;
            bool pbrOn = false;
            bool detailedPipelineSet = false;
        };
        TerrainDiagnosticState terrainDiagnosticState(std::size_t uploadBudget = 16) const;
        const FoliageGpuStats &foliageStats() const { return foliageStats_; }
        const RockField *rockField() const { return rocks_.get(); }
        bool wireframeSupported() const { return wireframeSupported_; }
        double gpuMilliseconds() const { return gpuTimings_.totalMs; }
        const GpuPassTimings &gpuTimings() const { return gpuTimings_; }
        const CpuFrameTimings &cpuTimings() const { return cpuTimings_; }
        VkExtent2D renderExtent() const { return extent_; }
        void setLodDebug(bool enabled) { lodDebug_ = enabled; }
        void setPbrTerrain(bool enabled) { pbrTerrainEnabled_ = enabled; }
        bool pbrTerrain() const { return pbrTerrainEnabled_ && !detailedPipelineFailed_; }
        void setPbrTerrainRadius(double meters) { if (meters > 0.0) pbrTerrainRadius_ = meters; }
        double pbrTerrainRadius() const { return pbrTerrainRadius_; }
        const char* detailedFragmentName() const {
            switch (graphics_.materials) {
            case GraphicsTier::Low: return "planet-detailed-tier0.spv";
            case GraphicsTier::Medium: return "planet-detailed-tier1.spv";
            case GraphicsTier::High: return "planet-detailed-tier2.spv";
            default: return "planet-detailed.frag.spv";
            }
        }
        void advanceUniverse(double seconds)
        {
            if (!(seconds > 0.0) || !std::isfinite(seconds))
                return;
            universeSeconds_ += seconds > 30.0 ? 30.0 : seconds;
        }
        void setSolarHours(double hours) { universeSeconds_ = retargetSolarHours(universeSeconds_, hours); }
        double solarHours() const { return solarHoursFromUniverse(universeSeconds_); }
        double universeSeconds() const { return universeSeconds_; }
        void setRenderStage(int stage)
        {
            if (renderStage_ != stage)
                historyValid_ = false;
            renderStage_ = stage;
        }
        int renderStage() const { return renderStage_; }
        void setGraphics(const GraphicsSettings &settings);
        const GraphicsSettings &graphics() const { return graphics_; }
        void setRenderMask(const RenderMask &mask) { mask_ = mask; }
        const RenderMask &renderMask() const { return mask_; }
        void requestResize() { resizePending_ = true; }
        void setVisorFrame(VisorFrame frame);
        const std::string &deviceName() const { return deviceName_; }
        std::uint32_t swapchainGeneration() const { return swapchainGeneration_; }
        void stepCharacter(double deltaSeconds);
        void setCharacterPlayable(bool enabled);
        void placeCharacter(glm::dvec3 direction);
        void setCharacterCommand(const CharacterCommand &command);
        void addCharacterYaw(float radians);
        void cycleCharacterModel();
        void cycleCharacterClip();
        void pushCharacter();
        void toggleCharacterRagdoll();
        int activeCharacterModel() const { return activeCharacterMesh_; }
        const PhysicalCharacter *physicalCharacter() const { return character_.get(); }

    private:
        struct Buffer
        {
            VkBuffer handle = VK_NULL_HANDLE;
            VmaAllocation allocation = nullptr;
            void *mapped = nullptr;
        };
        struct Image
        {
            VkImage handle = VK_NULL_HANDLE;
            VkImageView view = VK_NULL_HANDLE;
            VmaAllocation allocation = nullptr;
        };

        SDL_Window *window_;
        VulkanDiagnostics &diagnostics_;
        VkInstance instance_ = VK_NULL_HANDLE;
        VkDebugUtilsMessengerEXT messenger_ = VK_NULL_HANDLE;
        VkSurfaceKHR surface_ = VK_NULL_HANDLE;
        VkPhysicalDevice physicalDevice_ = VK_NULL_HANDLE;
        bool wireframeSupported_ = false;
        VkPipeline wirePipeline_ = VK_NULL_HANDLE;
        VkDevice device_ = VK_NULL_HANDLE;
        VkQueue queue_ = VK_NULL_HANDLE;
        std::uint32_t queueFamily_ = 0;
        VmaAllocator allocator_ = nullptr;
        VkSwapchainKHR swapchain_ = VK_NULL_HANDLE;
        VkFormat colorFormat_ = VK_FORMAT_UNDEFINED;
        VkExtent2D extent_{};
        std::vector<VkImage> images_;
        std::vector<VkImageView> imageViews_;
        std::vector<VkSemaphore> presentSemaphores_;
        std::vector<bool> imageInitialized_;
        VkImage depth_ = VK_NULL_HANDLE;
        VkImageView depthView_ = VK_NULL_HANDLE;
        VmaAllocation depthAllocation_ = nullptr;
        VkDescriptorSetLayout cloudSetLayout_ = VK_NULL_HANDLE;
        VkDescriptorPool cloudPool_ = VK_NULL_HANDLE;
        VkDescriptorSet cloudSet_ = VK_NULL_HANDLE;
        VkSampler cloudSampler_ = VK_NULL_HANDLE;
        Image cloudCover_;
        Image waterMap_;
        Buffer waterStaging_;
        VkSampler waterSampler_ = VK_NULL_HANDLE;
        VkImageLayout waterLayout_ = VK_IMAGE_LAYOUT_UNDEFINED;
        HydrologyField hydrology_;
        glm::dvec3 hydroAnchor_{0.0};
        glm::dvec3 hydroEast_{1.0, 0.0, 0.0};
        glm::dvec3 hydroNorth_{0.0, 0.0, 1.0};
        glm::vec2 hydroCenter_{0.0f};
        double hydroClock_ = -1.0;
        bool hydroReady_ = false;
        Image shadowMap_;
        std::array<VkImageView, 3> shadowLayerViews_{};
        std::uint32_t shadowMapSize_ = 2048;
        int shadowCascades_ = 3;
        std::array<float, 3> cascadeRadius_{42.0f, 150.0f, 620.0f};
        GraphicsSettings graphics_{};
        RenderMask mask_{};
        bool graphicsDirty_ = false;
        float appliedAnisotropy_ = 8.0f;
        float appliedTerrainBias_ = 0.0f;
        float appliedGrassBias_ = -0.35f;
        VkSampler shadowSampler_ = VK_NULL_HANDLE;
        VkSampler terrainSampler_ = VK_NULL_HANDLE;
        TerrainMaterialLibrary terrainMaterials_;
        Image terrainAlbedoRough_;
        Image terrainNormalHeightAo_;
        Buffer sceneUniforms_;
        bool shadowInitialized_ = false;
        Buffer cloudStaging_;
        struct CloudCoverUpdate
        {
            PlanetConfig config;
            double time = 0;
            std::vector<std::uint8_t> pixels;
        };
        std::future<CloudCoverUpdate> cloudCoverUpdate_;
        std::vector<std::uint8_t> cloudCoverPixels_;
        double cloudCoverTime_ = -1.0e30;
        std::uint32_t cloudCoverSeed_ = ~0u;
        bool cloudShaderReady_ = false;
        VkDescriptorSetLayout foliageSetLayout_ = VK_NULL_HANDLE;
        VkDescriptorPool foliagePool_ = VK_NULL_HANDLE;
        VkDescriptorSet foliageSet_ = VK_NULL_HANDLE;
        VkSampler foliageSampler_ = VK_NULL_HANDLE;
        VkPipelineLayout pipelineLayout_ = VK_NULL_HANDLE;
        VkPipelineLayout foliagePipelineLayout_ = VK_NULL_HANDLE;
        VkPipeline pipeline_ = VK_NULL_HANDLE;
        VkPipeline detailedPipeline_ = VK_NULL_HANDLE;
        bool pbrTerrainEnabled_ = false;
        bool detailedPipelineFailed_ = false;
        double pbrTerrainRadius_ = 900.0;
        VkPipeline orbitPipeline_ = VK_NULL_HANDLE;
        VkPipeline waterPipeline_ = VK_NULL_HANDLE;
        Buffer waterVertices_;
        Buffer waterIndices_;
        std::uint32_t waterIndexCount_ = 0;
        VkDeviceSize waterVertexBytes_ = 0;
        VkDeviceSize waterIndexBytes_ = 0;
        struct WaterVertex
        {
            glm::vec3 position{0.0f};
            float depth = 0.0f;
            glm::vec3 normal{0.0f, 1.0f, 0.0f};
            float edge = 0.0f;
        };
        std::vector<WaterVertex> waterCpu_;
        glm::dvec3 waterMeshOrigin_{};
        double waterMeshClock_ = -1.0;
        bool waterMeshDirty_ = false;
        std::vector<std::uint32_t> waterIndicesCpu_;
        std::vector<float> waterBedCpu_;
        std::vector<float> waterGeneratedCpu_;
        std::vector<float> waterBoundaryCpu_;
        VkPipeline companionPipeline_ = VK_NULL_HANDLE;
        VkPipeline foliagePipeline_ = VK_NULL_HANDLE;
        VkPipeline grassPipeline_ = VK_NULL_HANDLE;
        VkPipelineLayout grassPipelineLayout_ = VK_NULL_HANDLE;
        VkPipeline skyPipeline_ = VK_NULL_HANDLE;
        VkPipelineLayout skyPipelineLayout_ = VK_NULL_HANDLE;
        VkPipeline shadowTerrainPipeline_ = VK_NULL_HANDLE;
        VkPipeline shadowFoliagePipeline_ = VK_NULL_HANDLE;
        VkPipeline characterPipeline_ = VK_NULL_HANDLE;
        VkPipeline shadowCharacterPipeline_ = VK_NULL_HANDLE;
        VkPipelineLayout characterPipelineLayout_ = VK_NULL_HANDLE;
        VkDescriptorSetLayout characterSetLayout_ = VK_NULL_HANDLE;
        VkDescriptorPool characterPool_ = VK_NULL_HANDLE;
        VkDescriptorSet characterSet_ = VK_NULL_HANDLE;
        Buffer characterBoneUbo_;
        struct GpuCharacterMesh
        {
            CharacterSkeleton skeleton;
            Buffer vertices;
            Buffer indices;
            std::uint32_t indexCount = 0;
            std::string name;
        };
        std::array<GpuCharacterMesh, 2> characterMeshes_{};
        int activeCharacterMesh_ = 0;
        std::unique_ptr<PhysicalCharacter> character_;
        std::vector<glm::mat4> characterPaletteScratch_;
        glm::dvec3 lastShadowCharacterPos_{1e30, 1e30, 1e30};
        float lastShadowHeading_ = 1e30f;
        struct CampAnchor
        {
            glm::dvec3 base{};
            glm::dvec3 light{};
        };
        std::array<CampAnchor, 2> camps_{};
        Buffer campVertices_;
        Buffer campIndices_;
        std::uint32_t campIndexCount_ = 0;
        Buffer flameVertices_;
        Buffer flameIndices_;
        std::uint32_t flameIndexCount_ = 0;
        Image campAlbedo_;
        VkSampler campSampler_ = VK_NULL_HANDLE;
        VkPipeline campPipeline_ = VK_NULL_HANDLE;
        VkPipeline flamePipeline_ = VK_NULL_HANDLE;
        VkPipeline shadowCampPipeline_ = VK_NULL_HANDLE;
        VkPipelineLayout campLayout_ = VK_NULL_HANDLE;
        VkPipelineLayout flameLayout_ = VK_NULL_HANDLE;
        Image localShadow_;
        Image localShadowBake_;
        std::array<VkImageView, 12> localFaces_{};
        std::array<VkImageView, 12> localBakeFaces_{};
        VkSampler localShadowSampler_ = VK_NULL_HANDLE;
        bool localBakeValid_ = false;
        VkImageLayout localLiveLayout_ = VK_IMAGE_LAYOUT_UNDEFINED;
        VkImageLayout localBakeLayout_ = VK_IMAGE_LAYOUT_UNDEFINED;
        glm::mat4 localFaceVP_[6]{};
        VkQueryPool waterOcclusionQuery_ = VK_NULL_HANDLE;
        bool waterOcclusionPending_ = false;
        bool waterOcclusionKnown_ = false;
        bool waterWasVisible_ = true;
        glm::dvec3 waterQueryPosition_{0.0};
        glm::dquat waterQueryOrientation_{1.0, 0.0, 0.0, 0.0};
        double waterQueryFocalMm_ = 0.0;
        VkQueryPool timestamps_ = VK_NULL_HANDLE;
        std::uint32_t timestampBits_ = 0;
        float timestampPeriod_ = 0;
        bool timestampsPending_ = false;
        CpuFrameTimings cpuTimings_;
        GpuPassTimings gpuTimings_{};
        glm::dvec3 shadowAnchor_{1e30, 1e30, 1e30};
        glm::dvec3 textureOrigin_{1e30, 1e30, 1e30};
        double lastShadowSolarHours_ = -1e30;
        glm::vec3 lastShadowSunDirection_{0.0f};
        std::uint64_t lastShadowTerrainRev_ = ~0ull;
        std::array<glm::mat4, 3> cachedCascadeVP_{};
        glm::mat4 frameVP_{1.0f};
        glm::mat4 prevViewProjection_{1.0f};
        Image hdrColor_;
        Image waterSceneDepth_;
        Image waterSceneColor_;
        Image waterReflectionColor_;
        Image waterReflectionDepth_;
        VkExtent2D waterReflectionExtent_{};
        glm::mat4 waterReflectionVP_{1.0f};
        glm::vec4 waterReflectionPlane_{};
        bool waterReflectionReady_ = false;
        bool waterReflectionActive_ = false;
        Buffer waterViewUniforms_;
        bool waterSceneDepthReady_ = false;
        std::array<Image, 2> historyColor_{};
        Image lumImage_;
        Image hizDepth_;
        std::array<VkImageView, 10> hizLevelViews_{};
        VkSampler hizSampler_ = VK_NULL_HANDLE;
        VkDescriptorSetLayout hizSetLayout_ = VK_NULL_HANDLE;
        VkDescriptorPool hizPool_ = VK_NULL_HANDLE;
        VkDescriptorSet hizSet_ = VK_NULL_HANDLE;
        VkPipelineLayout hizPipelineLayout_ = VK_NULL_HANDLE;
        VkPipeline hizPipeline_ = VK_NULL_HANDLE;
        Buffer hizPushBuffer_;
        Buffer lumReadback_;
        Buffer postParams_;
        VkPipeline postPipeline_ = VK_NULL_HANDLE;
        VkPipeline loglumPipeline_ = VK_NULL_HANDLE;
        VkPipelineLayout postLayout_ = VK_NULL_HANDLE;
        VkDescriptorSetLayout postSetLayout_ = VK_NULL_HANDLE;
        VkDescriptorPool postPool_ = VK_NULL_HANDLE;
        VkDescriptorSet postSet_ = VK_NULL_HANDLE;
        VkSampler postSampler_ = VK_NULL_HANDLE;
        VkSampler depthSampler_ = VK_NULL_HANDLE;
        float adaptedExposure_ = 1.0f;
        double exposureStamp_ = -1.0;
        bool historyValid_ = false;
        bool lumPending_ = false;
        bool hdrReady_ = false;
        bool lumReady_ = false;
        int historyWrite_ = 0;
        VkImageLayout historyLayout_[2] = {VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_UNDEFINED};
        glm::dvec3 prevCameraPosition_{1e30, 1e30, 1e30};
        glm::dquat prevCameraOrientation_{1, 0, 0, 0};
        double prevCameraFocalLengthMm_ = 0.0;
        int taaFrame_ = 1;
        VkFormat sceneFormat_ = VK_FORMAT_R16G16B16A16_SFLOAT;
        TreeLibrary treeLibrary_;
        GrassLibrary grassLibrary_;
        Buffer treeVertices_;
        Buffer treeIndices_;
        Buffer moonVertices_;
        Buffer moonIndices_;
        std::vector<TerrainPatch> moonPatches_;
        Buffer companionVertices_;
        Buffer companionIndices_;
        std::vector<TerrainPatch> companionPatches_;
        MoonConfig moonConfig_;
        SolarSystemConfig system_;
        double universeSeconds_ = (17.35 - 12.0) * 3600.0;
        int renderStage_ = 4;
        Buffer grassMesh_;
        Buffer grassIndices_;
        Image grassAlbedo_;
        VkSampler grassSampler_ = VK_NULL_HANDLE;
        Buffer foliageInstances_;
        Buffer foliageDrawInstances_;
        Buffer foliageReflectionInstances_;
        std::size_t foliageReflectionCapacity_ = 0;
        std::size_t foliageDrawCapacity_ = 0;
        Buffer shadowDrawInstances_;
        std::size_t shadowDrawCapacity_ = 0;
        struct VisibleFoliage
        {
            std::uint32_t first, count, key;
        };
        std::vector<VisibleFoliage> visibleFoliage_;
        std::vector<VisibleFoliage> shadowFoliage_;
        std::vector<FoliageInstance> drawScratch_;
        std::vector<FoliageInstance> shadowScratch_;
        Image barkArray_;
        Image leafArray_;
        Image treeImpostorAlbedo_;
        Image treeImpostorNormals_;
        std::size_t foliageCapacity_ = 0;
        FoliageGpuStats foliageStats_;
        std::shared_ptr<const FoliageSnapshot> foliage_;
        std::shared_ptr<const RockField> rocks_;
        Buffer rockVertices_;
        Buffer rockIndices_;
        std::size_t rockVertexCapacity_ = 0;
        std::size_t rockIndexCapacity_ = 0;
        VkPipeline rockPipeline_ = VK_NULL_HANDLE;
        VkPipeline shadowRockPipeline_ = VK_NULL_HANDLE;
        VkCommandPool commandPool_ = VK_NULL_HANDLE;
        VkCommandBuffer commandBuffer_ = VK_NULL_HANDLE;
        VkFence frameFence_ = VK_NULL_HANDLE;
        VkSemaphore acquireSemaphore_ = VK_NULL_HANDLE;
        struct GpuChunk
        {
            Buffer vertices;
            Buffer indices;
            glm::dvec3 origin{};
            glm::vec3 boundsCenter{};
            float boundsRadius = 0;
            std::uint32_t indexCount = 0;
            std::size_t bytes = 0;
        };
        Buffer capture_;
        std::map<ChunkKey, GpuChunk> terrainChunks_;
        std::vector<ChunkKey> activeTerrain_;
        std::shared_ptr<const TerrainSnapshot> pendingTerrain_;
        std::shared_ptr<const TerrainSnapshot> queuedTerrain_;
        std::size_t uploadCursor_ = 0;
        TerrainGpuStats terrainStats_;
        bool lodDebug_ = false;
        std::string deviceName_;
        bool resizePending_ = false;
        bool captureSupported_ = false;
        std::unique_ptr<VisorOverlay> visorOverlay_;
        VisorFrame visorFrame_;
        bool depthInitialized_ = false;
        std::uint32_t swapchainGeneration_ = 0;

        void uploadTerrain(std::size_t budget = 16);
        void createInstance(bool validation);
        void createDevice();
        void createCommands();
        bool createSwapchain();
        void createPipeline(bool foliage = false, bool softCompanion = false, bool rocks = false, bool wire = false, bool orbit = false, bool detailed = false);
        void ensureDetailedPipeline();
        void uploadRocks(std::shared_ptr<const RockField> snapshot);
        void drawRocks(const Camera &camera, const PlanetConfig &config, const glm::mat4 *projection = nullptr, bool shadow = false);
        void createWaterPipeline();
        void drawWater(const Camera &camera);
        void renderWaterReflection(const Camera &camera, const PlanetConfig &config, const CelestialState &celestial);
        void createGrassPipeline();
        void createSkyPipeline();
        void createCharacterPipeline();
        void createShadowPipelines();
        void renderShadowPass(const Camera &camera, const PlanetConfig &config, const CelestialState &celestial);
        void applyGraphicsResources();
        void recreateShadowMap();
        void recreateMaterialSamplers();
        void recreateWaterMap();
        void bindShadowMap();
        void updateHydrology(const Camera &camera, const PlanetConfig &config);
        void uploadHydrology();
        void updateCharacterBones();
        void loadCampfire();
        void renderLocalShadows(const Camera &camera, const PlanetConfig &config);
        void drawCampMeshes(const glm::mat4 &viewProjection, const glm::dvec3 &spaceOrigin, bool flames);
        void createFrameTargets();
        void destroyFrameTargets();
        void createHiZ();
        void destroyHiZ();
        void generateHiZ();
        void renderPost(std::uint32_t swapIndex, const Camera &camera);
        void loadTreeAssets();
        void loadCharacterAssets(const PlanetConfig &config);
        void drawCharacter(const Camera &camera, const PlanetConfig &config, bool shadowPass = false, const glm::mat4 &shadowVP = glm::mat4(1.0f));
        void createCloudCover();
        void updateCloudCover(VkCommandBuffer command, const PlanetConfig &config, double timeSeconds);
        void uploadFoliage(std::shared_ptr<const FoliageSnapshot> snapshot);
        void drawFoliage(const Camera &camera, const PlanetConfig &config, const glm::mat4 *reflectionVP = nullptr);
        Buffer createBuffer(VkDeviceSize size, VkBufferUsageFlags usage, bool readback = false);
        Image createTextureArray(const TreeTextureLayer layers[TreeLibrary::kSpecies]);
        Image createMipTextureArray(const std::vector<std::uint8_t> &payload, std::uint32_t baseSize, std::uint32_t mipLevels, std::uint32_t layers, std::uint32_t layerMipBytes, bool srgb = false);
        void destroyBuffer(Buffer &buffer);
        void destroyImage(Image &image);
        void destroySwapchain();
        void cleanup() noexcept;
        void saveCapture(const std::filesystem::path &path);
    };

    void listVulkanCapabilities();

}
