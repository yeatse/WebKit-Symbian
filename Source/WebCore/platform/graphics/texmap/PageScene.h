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
        enum class Kind : uint8_t { Document, Fixed, Sticky, Scroller };
        Kind kind { Kind::Document };
        unsigned parent { 0 }; // of the last two kinds, a group before this one
        // Of a sticky box: the part of its scroller that it is held in, and its
        // offset, at the scene's scroll position.
        StickyPositionViewportConstraints constraints { };
        FloatRect constrainingRect { };
        FloatSize offset { };
        // Of a box that scrolls by itself.
        uint32_t scroller { 0 };
        FloatPoint scrollPosition { };
        bool pinned { false }; // Its contents must not move without the page.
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

    // Where a scroller takes touches, over the quads before it.
    struct ScrollerBox {
        FloatRect rect;
        unsigned firstQuad { 0 };
        unsigned group { fixedGroup }; // that of the contents
        int clip { -1 };
        friend bool operator==(const ScrollerBox&, const ScrollerBox&) = default;
    };

    Vector<Group, 4> groups;
    Vector<ScrollerBox> scrollerBoxes;
    Vector<Clip> clips;
    Vector<Mask> masks;
    Vector<Quad> quads;
    IntSize viewSize;
    IntPoint scrollPosition;
    IntPoint minimumScrollPosition;
    IntPoint maximumScrollPosition;
    float scale { 1 }; // of the document
    SRGBA<float> background { 1, 1, 1, 1 }; // where tiles are missing

    struct ScrollerPosition {
        uint32_t scroller { 0 };
        FloatPoint position;
        friend bool operator==(const ScrollerPosition&, const ScrollerPosition&) = default;
    };
    // How far each group is from its place in the scene.
    WEBCORE_EXPORT Vector<FloatSize, 8> groupOffsets(const IntPoint& scrollPosition, std::span<const ScrollerPosition>) const;
    // Whether a group only moves by scrollers, if at all.
    bool isOnFixedBox(unsigned group) const;
    WEBCORE_EXPORT bool isPinned(uint32_t scroller) const;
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
        m_scene.groups.append({ .kind = PageScene::Group::Kind::Document });
        m_scene.groups.append({ .kind = PageScene::Group::Kind::Fixed });
    }

    WEBCORE_EXPORT void setGroup(const TextureMapperLayer&, unsigned);
    // The scroller that holds the box, or none for the page.
    WEBCORE_EXPORT void setSticky(const TextureMapperLayer&, const StickyPositionViewportConstraints&, const FloatRect& constrainingRect, uint32_t scroller);
    // The layer moves its children by the scroll offset of a box.
    // isBox if it is that of the box, not of something positioned in it.
    WEBCORE_EXPORT void setScroller(const TextureMapperLayer&, uint32_t scroller, bool isBox);
    // Null when the scene shows the page, otherwise what it lacks.
    ASCIILiteral unsupported() const { return m_unsupported; }

    PageScene& scene() { return m_scene; }
    unsigned groupFor(const TextureMapperLayer&, unsigned inherited);
    unsigned groupForChildren(const TextureMapperLayer&, const TransformationMatrix&, const FloatRect& box, const FloatPoint& scrollPosition, const Place&);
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
    struct Scroller {
        uint32_t identifier { 0 };
        bool isBox { false };
    };
    HashMap<const TextureMapperLayer*, Scroller> m_scrollers;
    struct Sticky {
        StickyPositionViewportConstraints constraints;
        FloatRect constrainingRect;
        uint32_t scroller;
    };
    HashMap<const TextureMapperLayer*, Sticky> m_stickies;
    ASCIILiteral m_unsupported;
};

} // namespace WebCore

#endif
