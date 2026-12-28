/* Copyright (C) 2026 The symbian-webkit authors. All rights reserved.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#pragma once

#if OS(SYMBIAN) && USE(TEXTURE_MAPPER)

#include "AffineTransform.h"
#include "BitmapTexture.h"
#include "Color.h"
#include "FloatPoint.h"
#include "FloatRect.h"
#include "FloatRoundedRect.h"
#include "IntPoint.h"
#include "ScrollingConstraints.h"
#include <wtf/HashMap.h>
#include <wtf/ThreadSafeRefCounted.h>
#include <wtf/Vector.h>

namespace WebCore {

class TextureMapperLayer;
class TransformationMatrix;

// What a frame of the page looks like, as textured rectangles that another
// thread can draw at any scroll position of the document without WebCore.
class PageScene final : public ThreadSafeRefCounted<PageScene> {
public:
    static Ref<PageScene> create() { return adoptRef(*new PageScene); }

    // How a part of the page follows the scroll position.
    struct Group {
        enum class Kind : uint8_t { Document, Fixed, Sticky };
        Kind kind { Kind::Document };
        StickyPositionViewportConstraints constraints;
        FloatSize offset; // of the sticky box at the scene's scroll position
        friend bool operator==(const Group&, const Group&) = default;
    };
    static constexpr unsigned documentGroup = 0;
    static constexpr unsigned fixedGroup = 1;

    struct Clip {
        FloatRect rect;
        float radius { 0 };
        unsigned group { fixedGroup };
        int parent { -1 };
        friend bool operator==(const Clip&, const Clip&) = default;
    };

    // Alpha that everything in a layer is drawn through.
    struct Mask {
        Ref<BitmapTexture> texture;
        // From the view to the texture's unit square.
        AffineTransform toTexture;
        friend bool operator==(const Mask& a, const Mask& b) { return a.texture.ptr() == b.texture.ptr() && a.toTexture == b.toTexture; }
    };

    struct Quad {
        RefPtr<BitmapTexture> texture; // or a color
        SRGBA<float> color { 0, 0, 0, 0 }; // premultiplied
        std::array<FloatPoint, 4> points; // top left, bottom left, top right, bottom right
        float opacity { 1 };
        unsigned group { documentGroup };
        int clip { -1 };
        int mask { -1 };
        bool blends { true };
        friend bool operator==(const Quad&, const Quad&) = default;
    };

    Vector<Group, 4> groups;
    Vector<Clip> clips;
    Vector<Mask> masks;
    Vector<Quad> quads;
    IntSize viewSize;
    IntPoint scrollPosition;
    IntPoint minimumScrollPosition;
    IntPoint maximumScrollPosition;
    float scale { 1 }; // of the document
    SRGBA<float> background { 1, 1, 1, 1 }; // where tiles are missing
    // The part of the page that viewport constraints are relative to.
    FloatRect constrainingRect;

    WEBCORE_EXPORT FloatSize groupOffset(unsigned group, const IntPoint& scrollPosition) const;
    WEBCORE_EXPORT bool looksLike(const PageScene&) const;

private:
    PageScene() = default;
};

// Collects the layers of a page into a scene.
class PageSceneBuilder {
public:
    struct Place {
        unsigned group { PageScene::fixedGroup };
        int clip { -1 };
        int mask { -1 };
    };

    explicit PageSceneBuilder(PageScene& scene)
        : m_scene(scene)
    {
        m_scene.groups.append({ PageScene::Group::Kind::Document, { }, { } });
        m_scene.groups.append({ PageScene::Group::Kind::Fixed, { }, { } });
    }

    WEBCORE_EXPORT void setGroup(const TextureMapperLayer&, unsigned);
    WEBCORE_EXPORT unsigned addStickyGroup(const StickyPositionViewportConstraints&);
    // Null when the scene shows the page, otherwise what it lacks.
    ASCIILiteral unsupported() const { return m_unsupported; }

    PageScene& scene() { return m_scene; }
    unsigned groupFor(const TextureMapperLayer& layer, unsigned inherited) const
    {
        // A box stuck to the viewport holds everything in it.
        if (inherited != PageScene::documentGroup && !(inherited == PageScene::fixedGroup && m_groups.get(&layer) == PageScene::documentGroup + 1))
            return inherited;
        auto group = m_groups.get(&layer);
        return group ? group - 1 : inherited;
    }
    // For something a scene cannot hold; it matters when on screen.
    void lacks(ASCIILiteral, const TransformationMatrix&, const FloatRect&);
    void addTexture(BitmapTexture&, const TransformationMatrix&, const FloatRect&, float opacity, bool blends, const Place&);
    void addColor(const Color&, const TransformationMatrix&, const FloatRect&, float opacity, const Place&);
    // Transparent pixels over all that is below. False when the scene cannot keep
    // them in place: what shows through does not follow the thread's scrolling.
    bool addHole(const TransformationMatrix&, const FloatRect&, float opacity, const Place&);
    // rect is that of the texture. False when it cannot be one.
    bool addMask(BitmapTexture&, const TransformationMatrix&, const FloatRect&, Place&);
    std::optional<int> addClip(const TransformationMatrix&, const FloatRoundedRect&, unsigned group, int parent);

private:
    bool isNearView(const FloatRect&) const;

    PageScene& m_scene;
    // Group numbers plus one.
    HashMap<const TextureMapperLayer*, unsigned> m_groups;
    ASCIILiteral m_unsupported;
};

} // namespace WebCore

#endif
