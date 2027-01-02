#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <osg/Program>
#include <osg/Shader>
#include <osg/ref_ptr>

#include <components/common/locking/mutex.hpp>

namespace Disk {
class FileSystem;
}

namespace osgViewer {
class Viewer;
}

namespace Shader {
struct HotReloadManager;

/// @brief Reads shader template files and turns them into a concrete shader, based on a list of define's.
/// @par Shader templates can get the value of a define with the syntax @define.
class ShaderManager {
public:
    friend HotReloadManager;
    ShaderManager();
    ~ShaderManager();

    /// Where the shaders' sources are, and what reads them.
    void setShaderPath(Disk::FileSystem& disk, const std::filesystem::path& path);

    using DefineMap = std::map<std::string, std::string>;

    /// Create or retrieve a shader instance.
    /// @param templateName The path of the shader template.
    /// @param defines Define values that can be retrieved by the shader template.
    /// @param shaderType The type of shader (usually vertex or fragment shader).
    /// @note May return nullptr on failure.
    /// @note Thread safe, use getShaderInternal within the ShaderManager if you've already locked the mutex.
    osg::ref_ptr<osg::Shader> getShader(
        std::string templateName,
        const DefineMap& defines = {},
        std::optional<osg::Shader::Type> type = std::nullopt
    );

    using SamplerBindingMap = std::map<std::string, std::int32_t>;

    /// @param samplers Sampler uniforms to bind once per linked program instead of on every stateset.
    osg::ref_ptr<osg::Program> getProgram(
        const std::string& templateName,
        const DefineMap& defines = {},
        const osg::Program* programTemplate = nullptr,
        const SamplerBindingMap& samplers = {}
    );

    osg::ref_ptr<osg::Program> getProgram(
        const osg::ref_ptr<osg::Shader>& vertexShader,
        const osg::ref_ptr<osg::Shader>& fragmentShader,
        const osg::Program* programTemplate = nullptr,
        const SamplerBindingMap& samplers = {}
    );

    const osg::Program* getProgramTemplate() const { return mProgramTemplate; }

    void setProgramTemplate(const osg::Program* program) { mProgramTemplate = program; }

    /// Clone an osg::Program including bindUniformBlocks that osg::Program::clone does not copy for some reason.
    static osg::ref_ptr<osg::Program> cloneProgram(const osg::Program*);

    /// Get (a copy of) the DefineMap used to construct all shaders
    DefineMap getGlobalDefines();

    /// Set the DefineMap used to construct all shaders
    /// @param defines The DefineMap to use
    /// @note This will change the source code for any shaders already created, potentially causing problems if
    /// they're being used to render a frame. It is recommended that any associated Viewers have their threading
    /// stopped while this function is running if any shaders are in use.
    void setGlobalDefines(DefineMap& globalDefines);

    void releaseGLObjects(osg::State* state);

    bool createSourceFromTemplate(
        std::string& source,
        std::vector<std::string>& linkedShaderTemplateNames,
        const std::string& templateName,
        const ShaderManager::DefineMap& defines
    );

    void setMaxTextureUnits(std::int32_t maxTextureUnits) { mMaxTextureUnits = maxTextureUnits; }

    std::int32_t getMaxTextureUnits() const { return mMaxTextureUnits; }

    std::int32_t getAvailableTextureUnits() const { return mMaxTextureUnits - mReservedTextureUnits; }

    enum class Slot { OpaqueDepthTexture, OpaqueColorTexture, SkyTexture, ShadowMaps, SLOT_COUNT };

    std::int32_t reserveGlobalTextureUnits(Slot slot, std::int32_t count = 1);

    void update(osgViewer::Viewer& viewer);
    void setHotReloadEnabled(bool value);
    void triggerShaderReload();

private:
    osg::ref_ptr<osg::Shader> getShaderInternal(
        std::string templateName,
        const DefineMap& defines = {},
        std::optional<osg::Shader::Type> type = std::nullopt
    );
    void getLinkedShaders(
        const osg::ref_ptr<osg::Shader>& shader,
        const std::vector<std::string>& linkedShaderNames,
        const DefineMap& defines
    );
    void addLinkedShaders(const osg::ref_ptr<osg::Shader>& shader, const osg::ref_ptr<osg::Program>& program);

    /// Null until `setShaderPath`, before which there is no shader.
    Disk::FileSystem* mDisk = nullptr;
    std::filesystem::path mPath;

    DefineMap mGlobalDefines;

    // <name, code>
    using TemplateMap = std::map<std::string, std::string>;
    TemplateMap mShaderTemplates;

    using MapKey = std::pair<std::string, DefineMap>;
    using ShaderMap = std::map<MapKey, osg::ref_ptr<osg::Shader>>;
    ShaderMap mShaders;

    using ProgramMap
        = std::map<std::pair<osg::ref_ptr<osg::Shader>, osg::ref_ptr<osg::Shader>>, osg::ref_ptr<osg::Program>>;
    ProgramMap mPrograms;

    using ShaderList = std::vector<osg::ref_ptr<osg::Shader>>;
    using LinkedShadersMap = std::map<osg::ref_ptr<osg::Shader>, ShaderList>;
    LinkedShadersMap mLinkedShaders;

    Mutex mMutex{ "shaders" };

    osg::ref_ptr<const osg::Program> mProgramTemplate;

    std::int32_t mMaxTextureUnits = 0;
    std::int32_t mReservedTextureUnits = 0;
    std::unique_ptr<HotReloadManager> mHotReloadManager;

    struct ReservedTextureUnits {
        std::int32_t index = -1;
        std::int32_t count = 0;
    };

    std::array<ReservedTextureUnits, static_cast<std::int32_t>(Slot::SLOT_COUNT)> mReservedTextureUnitsBySlot = {};
};

bool parseForeachDirective(std::string& source, const std::string& templateName, std::size_t foundPos);
bool parseLinkDirective(
    std::string& source,
    std::string& linkTarget,
    const std::string& templateName,
    std::size_t foundPos
);

bool parseDefines(
    std::string& source,
    const ShaderManager::DefineMap& defines,
    const ShaderManager::DefineMap& globalDefines,
    const std::string& templateName
);

bool parseDirectives(
    std::string& source,
    std::vector<std::string>& linkedShaderTemplateNames,
    const ShaderManager::DefineMap& defines,
    const ShaderManager::DefineMap& globalDefines,
    const std::string& templateName
);

ShaderManager::DefineMap getDefaultDefines();
} // namespace Shader
