#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include <osg/Vec2f>
#include <osg/Vec3f>
#include <osg/Vec4f>
#include <yaml-cpp/yaml.h>

#include <components/common/language/result.hpp>
#include <components/debug/debuglog.hpp>
#include <components/disk/filesystem.hpp>
#include <components/files/conversion.hpp>
#include <components/platform/wholefile.hpp>
#include <components/serialization/osgyaml.hpp>

namespace Settings {
/*
 * Manages the shader.yaml file which is auto-generated and lives next to settings.cfg.
 * This YAML file is simply a mapping of technique name to a list of uniforms and their values.
 * Currently only vec2f, vec3f, vec4f, int, and float uniforms are supported.
 *
 * config:
 *   TECHNIQUE:
 *    MY_FLOAT: 10.34
 *    MY_VEC2: [0.23, 0.34]
 *   TECHNIQUE2:
 *    MY_VEC3: [0.22, 0.33, 0.20]
 */
class ShaderManager {
public:
    enum class Mode { Normal, Debug };

    ShaderManager() = default;
    ~ShaderManager() = default;
    ShaderManager(const ShaderManager&) = delete;
    ShaderManager& operator=(const ShaderManager&) = delete;

    static ShaderManager& get() {
        static ShaderManager instance;
        return instance;
    }

    Mode getMode() { return mMode; }

    void setMode(Mode mode) { mMode = mode; }

    template <class T>
    bool setValue(const std::string& tname, const std::string& uname, const T& value) {
        if (mData.IsNull()) {
            Log(Debug::Warning) << "Failed setting " << tname << ", " << uname << " : shader settings failed to load";
            return false;
        }

        mAssignedValues[tname][uname] = value;
        return true;
    }

    template <class T>
    std::optional<T> getValue(const std::string& tname, const std::string& uname) {
        if (mData.IsNull()) {
            Log(Debug::Warning) << "Failed getting " << tname << ", " << uname << " : shader settings failed to load";
            return std::nullopt;
        }

        try {
            YAML::Node value;
            if (const Value* assignedValue = findAssignedValue(tname, uname)) {
                std::visit([&](const auto& typedValue) { value = typedValue; }, *assignedValue);
            } else {
                value.reset(mData["config"][tname][uname]);
            }

            if (!value) {
                return std::nullopt;
            }

            return value.as<T>();
        } catch (const YAML::BadConversion&) {
            Log(Debug::Warning) << "Failed retrieving " << tname << ", " << uname
                                << " : mismatched types in config file.";
        }

        return std::nullopt;
    }

    bool load(Disk::FileSystem& disk, const std::filesystem::path& path) {
        mData = YAML::Null;
        mAssignedValues.clear();
        mPath = path;

        Log(Debug::Info) << "Loading shader settings file: " << mPath;

        // Nothing is kept yet where there is no file.
        Result<std::string, Platform::IoError> text = disk.readText(mPath);
        if (!text.isOk() && text.error().mFailure != Platform::IoFailure::NotFound) {
            Log(Debug::Error) << "Failed to read shader settings file " << mPath << ": "
                              << text.error().mCode.message();
            return false;
        }

        try {
            mData = YAML::Load(text.isOk() ? text.value() : std::string());
            mData.SetStyle(YAML::EmitterStyle::Block);

            if (!mData["config"]) {
                mData["config"] = YAML::Node();
            }

            return true;
        } catch (const YAML::Exception& e) {
            Log(Debug::Error) << "Shader settings failed to load, " << e.msg;
        }

        return false;
    }

    bool save(Disk::FileSystem& disk) {
        if (mData.IsNull()) {
            Log(Debug::Error) << "Shader settings failed to load, settings will not be saved: " << mPath;
            return false;
        }

        Log(Debug::Info) << "Saving shader settings file: " << mPath;

        YAML::Node data = YAML::Clone(mData);
        for (const auto& [tname, uniforms] : mAssignedValues) {
            for (const auto& [uname, value] : uniforms) {
                YAML::Node node = data["config"][tname][uname];
                std::visit([&](const auto& typedValue) { node = typedValue; }, value);
            }
        }

        YAML::Emitter out;
        out.SetMapFormat(YAML::Block);
        out << data;

        if (const Result<void, Platform::IoError> written
            = disk.writeWhole(mPath, std::string_view(out.c_str(), out.size()), Platform::Durability::Synced);
            !written.isOk()) {
            Log(Debug::Error) << "Failed saving shader settings file " << mPath << ": "
                              << written.error().mCode.message();
            return false;
        }

        return true;
    }

private:
    using Value = std::variant<
        bool,
        std::int32_t,
        float,
        osg::Vec2f,
        osg::Vec3f,
        osg::Vec4f,
        std::vector<std::int32_t>,
        std::vector<float>,
        std::vector<osg::Vec2f>,
        std::vector<osg::Vec3f>,
        std::vector<osg::Vec4f>>;

    const Value* findAssignedValue(const std::string& tname, const std::string& uname) const {
        const auto uniforms = mAssignedValues.find(tname);
        if (uniforms == mAssignedValues.end()) {
            return nullptr;
        }

        const auto value = uniforms->second.find(uname);
        return value == uniforms->second.end() ? nullptr : &value->second;
    }

    std::filesystem::path mPath;
    YAML::Node mData;
    std::map<std::string, std::map<std::string, Value>> mAssignedValues;
    Mode mMode = Mode::Normal;
};
} // namespace Settings
