#include "rendermanager.hpp"

#include <algorithm>
#include <bit>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <span>

#include <MyGUI_Diagnostic.h>
#include <MyGUI_FactoryManager.h>
#include <MyGUI_ITexture.h>
#include <MyGUI_IVertexBuffer.h>
#include <MyGUI_RenderFormat.h>
#include <MyGUI_VertexData.h>

#include <components/debug/debuglog.hpp>
#include <components/rtx/options/frameextents.hpp>

#include "additivelayer.hpp"
#include "paintedmirror.hpp"
#include "sharedtexture.hpp"
#include "slottexture.hpp"
#include "texture.hpp"

namespace MyGUIRtx
{
    namespace
    {
        static_assert(sizeof(MyGUI::Vertex) == sizeof(Rtx::GuiVertex),
            "the renderer reads MyGUI's own vertices, so the two have to be the same twenty-four bytes");

        /// MyGUI's vertices for one buffer, kept until the frame that draws them takes a copy.
        ///
        /// **No double buffering, unlike the other backend's.** That one hands its arrays to a draw
        /// thread that runs a frame behind; here the whole frame is gathered, copied and submitted
        /// between `collectDrawCalls` and its return, so there is never a second reader.
        ///
        /// **Made at the size MyGUI states when a draw fills it**, as the other backend makes its arrays: MyGUI
        /// sizes a buffer for every render item it makes, and the map window's entries made 40,718 of them, 369 MiB,
        /// hidden nearly always (`research/2026-11-16-host-memory-holders-repack.md`).
        class VertexBuffer final : public MyGUI::IVertexBuffer
        {
        public:
            void setVertexCount(std::size_t count) override { mCount = count; }
            std::size_t getVertexCount() const override { return mCount; }

            MyGUI::Vertex* lock() override
            {
                mVertices.resize(mCount);
                return mVertices.data();
            }
            void unlock() override {}

            std::span<const MyGUI::Vertex> get(std::size_t count) const
            {
                return std::span(mVertices).first(std::min(count, mVertices.size()));
            }

        private:
            std::size_t mCount = 0;
            std::vector<MyGUI::Vertex> mVertices;
        };
    }

    RenderManager::RenderManager(Rtx::GuiRenderer& renderer, Resource::ImageManager* imageManager, float scalingFactor)
        : GuiRenderManager(scalingFactor)
        , mRenderer(renderer)
        , mImageManager(imageManager)
    {
    }

    RenderManager::~RenderManager() = default;

    void RenderManager::initialise()
    {
        MYGUI_ASSERT(!mIsInitialise, getClassTypeName() << " initialised twice");

        mVertexFormat = MyGUI::VertexColourType::ColourABGR;
        mUpdate = false;

        const Rtx::FrameExtents extents = mRenderer.getExtents();
        setViewSize(static_cast<std::int32_t>(extents.mOutputWidth), static_cast<std::int32_t>(extents.mOutputHeight));

        mIsInitialise = true;
    }

    void RenderManager::shutdown()
    {
        // Nothing is attached to anything: the renderer is asked to draw and there is no graph to
        // take this back out of.
    }

    void RenderManager::registerFactories()
    {
        MyGUI::FactoryManager::getInstance().registerFactory<AdditiveLayer>("Layer");
    }

    void RenderManager::setAdditiveBlend(bool additive)
    {
        mBlend = additive ? Rtx::GuiBlend::Additive : Rtx::GuiBlend::Over;
    }

    bool RenderManager::checkTexture(MyGUI::ITexture* /*texture*/)
    {
        // Every texture this backend draws is one it made (`createTexture`, `shareTexture`), a
        // `SlotTexture` each, which `doRender` reads it as and asserts; it keeps no list of them to
        // look one up in, so this answers yes as the other backend does.
        return true;
    }

    bool RenderManager::isFormatSupported(MyGUI::PixelFormat /*format*/, MyGUI::TextureUsage /*usage*/)
    {
        return true;
    }

    MyGUI::IVertexBuffer* RenderManager::createVertexBuffer()
    {
        return new VertexBuffer();
    }

    void RenderManager::destroyVertexBuffer(MyGUI::IVertexBuffer* buffer)
    {
        delete buffer;
    }

    Texture& RenderManager::makeTexture(const std::string& name)
    {
        const auto it = mTextures.find(name);
        if (it != mTextures.end())
        {
            // **Emptied in place rather than replaced.** MyGUI hands these pointers to widgets and
            // asks for a texture under a name it already holds — a map tile remade, a save
            // thumbnail, a font rebuilt on a resize — and a widget still showing the old one must
            // not be left pointing at freed memory. The other backend keeps the address by holding
            // its textures by value; this one has to be told to.
            it->second->destroy();
            return *it->second;
        }

        return *mTextures.emplace(name, std::make_unique<Texture>(name, mRenderer, mImageManager)).first->second;
    }

    TextureHandle RenderManager::takeTexture(const std::string& name)
    {
        assert(!mTextures.contains(name) && "a texture taken under a name the interface already holds");
        return TextureHandle(&makeTexture(name), TextureDestroyer{ .mManager = this });
    }

    void TextureDestroyer::operator()(Texture* const texture) const
    {
        mManager->destroyTexture(texture);
    }

    MyGUI::ITexture* RenderManager::createTexture(const std::string& name)
    {
        return &makeTexture(name);
    }

    void RenderManager::destroyTexture(MyGUI::ITexture* texture)
    {
        if (texture == nullptr)
            return;

        const auto it = mTextures.find(texture->getName());
        MYGUI_ASSERT(it != mTextures.end(), "Texture '" << texture->getName() << "' not found");

        mTextures.erase(it);
    }

    MyGUI::ITexture* RenderManager::getTexture(const std::string& name)
    {
        if (name.empty())
            return nullptr;

        const auto it = mTextures.find(name);
        if (it == mTextures.end())
        {
            // **Loaded rather than looked up in MyGUI's data manager.** A name here is a path into
            // the game's virtual file system, which MyGUI knows nothing about; the image manager
            // resolves it and answers a missing file with a placeholder rather than a failure.
            MyGUI::ITexture* texture = createTexture(name);
            texture->loadFromFile(name);
            return texture;
        }

        return it->second.get();
    }

    void RenderManager::begin()
    {
        mVertices.clear();
        mBatches.clear();
    }

    std::unique_ptr<MyGUI::ITexture> RenderManager::shareTexture(osg::Texture2D& texture)
    {
        // Not in `mTextures`: MyGUI's table is keyed by name and this one has no name to be found
        // under. It belongs to the caller, who is drawing something it already owns.
        return std::make_unique<SharedTexture>(mRenderer, texture);
    }

    std::unique_ptr<MyGUI::ITexture> RenderManager::shareTexture(SceneUtil::PaintedTexture& texture)
    {
        return std::make_unique<PaintedMirror>(mRenderer, texture);
    }

    void RenderManager::doRender(MyGUI::IVertexBuffer* buffer, MyGUI::ITexture* texture, std::size_t count)
    {
        assert((texture == nullptr || dynamic_cast<SlotTexture*>(texture) != nullptr)
            && "a GUI texture this backend did not make");
        auto* texel = static_cast<SlotTexture*>(texture);
        if (texel == nullptr || count == 0)
            return;

        // A mirror reads its image here, once per draw, so what the game wrote since is what is drawn.
        texel->refresh();
        if (texel->getSlot().isNone())
            return;

        const std::span<const MyGUI::Vertex> vertices = static_cast<const VertexBuffer*>(buffer)->get(count);
        if (vertices.empty())
            return;

        const auto first = static_cast<std::uint32_t>(mVertices.size());
        // The same 24 bytes MyGUI writes, read as the renderer's own (`GuiVertex`): copied once, where a resize
        // wrote every vertex as nought ahead of the copy.
        for (const MyGUI::Vertex& vertex : vertices)
            mVertices.push_back(std::bit_cast<Rtx::GuiVertex>(vertex));

        mBatches.push_back(Rtx::GuiBatch{
            .mTexture = texel->getSlot(),
            .mFirstVertex = first,
            .mVertexCount = static_cast<std::uint32_t>(vertices.size()),
            .mBlend = mBlend,
        });
    }

    void RenderManager::end() {}

    void RenderManager::update(const float step)
    {
        onFrameEvent(step);
    }

    void RenderManager::collectDrawCalls()
    {
        if (!mIsInitialise)
            return;

        begin();
        onRenderToTarget(this, mUpdate);
        end();

        mUpdate = false;

        mRenderer.drawGui(mVertices, mBatches);
    }

    void RenderManager::setViewSize(std::int32_t width, std::int32_t height)
    {
        width = std::max(width, 1);
        height = std::max(height, 1);

        mViewSize = scaledView(width, height);

        mInfo.maximumDepth = 1;
        mInfo.hOffset = 0;
        mInfo.vOffset = 0;
        mInfo.aspectCoef = static_cast<float>(mViewSize.height) / static_cast<float>(mViewSize.width);
        mInfo.pixScaleX = 1.0f / static_cast<float>(mViewSize.width);
        mInfo.pixScaleY = 1.0f / static_cast<float>(mViewSize.height);

        onResizeView(mViewSize);
        mUpdate = true;
    }

    void RenderManager::registerShader(const std::string& shaderName, const std::string& /*vertexProgramFile*/,
        const std::string& /*fragmentProgramFile*/)
    {
        // The other backend compiles one and draws widgets with it; this one has a pipeline for each
        // of its five blends, built at startup, and no way to take another.
        Log(Debug::Warning) << "A GUI shader was asked for and this backend has none: " << shaderName;
    }
}
