/* Copyright (C) 2026 The symbian-webkit authors. All rights reserved.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include "config.h"
#include "PageScene.h"

#if OS(SYMBIAN) && USE(TEXTURE_MAPPER)

#include "TextureMapperLayer.h"
#include "TransformationMatrix.h"

namespace WebCore {

Vector<FloatSize, 8> PageScene::groupOffsets(const IntPoint& position, std::span<const ScrollerPosition> scrollers) const
{
    Vector<FloatSize, 8> offsets;
    for (auto& group : groups) {
        switch (group.kind) {
        case Group::Kind::Document:
            offsets.append(scrollPosition - position);
            break;
        case Group::Kind::Fixed:
            offsets.append({ });
            break;
        case Group::Kind::Scroller: {
            FloatSize moved;
            if (!group.pinned) {
                for (auto& scroller : scrollers) {
                    if (scroller.scroller == group.scroller)
                        moved = group.scrollPosition - scroller.position;
                }
            }
            offsets.append(offsets[group.parent] + FloatSize(std::round(moved.width() * scale), std::round(moved.height() * scale)));
            break;
        }
        case Group::Kind::Sticky: {
            // The box moves with what scrolls it, but for the change of its offset there.
            FloatSize moved = offsets[group.parent];
            FloatSize scrolled = moved;
            if (group.parent != documentGroup)
                scrolled -= offsets[groups[group.parent].parent];
            FloatRect rect = group.constrainingRect;
            rect.move(-scrolled.width() / scale, -scrolled.height() / scale);
            FloatSize change = group.constraints.computeStickyOffset(rect) - group.offset;
            offsets.append(moved + FloatSize(std::round(change.width() * scale), std::round(change.height() * scale)));
            break;
        }
        }
    }
    return offsets;
}

bool PageScene::isOnFixedBox(unsigned group) const
{
    while (groups[group].kind == Group::Kind::Scroller)
        group = groups[group].parent;
    return group == fixedGroup;
}

bool PageScene::isPinned(uint32_t scroller) const
{
    return groups.containsIf([&](auto& group) { return group.kind == Group::Kind::Scroller && group.scroller == scroller && group.pinned; });
}

bool PageScene::looksLike(const PageScene& other) const
{
    return viewSize == other.viewSize && scale == other.scale && scrollPosition == other.scrollPosition && background == other.background && quads == other.quads && masks == other.masks && clips == other.clips && groups == other.groups && scrollerBoxes == other.scrollerBoxes;
}

void PageSceneBuilder::setGroup(const TextureMapperLayer& layer, unsigned group)
{
    m_groups.set(&layer, group + 1);
}

void PageSceneBuilder::setSticky(const TextureMapperLayer& layer, const StickyPositionViewportConstraints& constraints, const FloatRect& constrainingRect, uint32_t scroller)
{
    m_stickies.set(&layer, Sticky { constraints, constrainingRect, scroller });
}

void PageSceneBuilder::setScroller(const TextureMapperLayer& layer, uint32_t scroller, bool isBox)
{
    m_scrollers.set(&layer, Scroller { scroller, isBox });
}

unsigned PageSceneBuilder::groupFor(const TextureMapperLayer& layer, unsigned inherited)
{
    using Kind = PageScene::Group::Kind;
    auto& holder = m_scene.groups[inherited];
    // A box that sticks holds everything in it.
    if (holder.kind == Kind::Sticky)
        return inherited;
    if (auto sticky = m_stickies.find(&layer); sticky != m_stickies.end()) {
        auto& [constraints, constrainingRect, scroller] = sticky->value;
        if (scroller ? holder.scroller != scroller : holder.kind != Kind::Document)
            return inherited;
        m_scene.groups.append({ .kind = Kind::Sticky, .parent = inherited, .constraints = constraints, .constrainingRect = constrainingRect, .offset = constraints.computeStickyOffset(constrainingRect) });
        return m_scene.groups.size() - 1;
    }
    unsigned group = m_groups.get(&layer);
    if (!group)
        return inherited;
    --group;
    // The document is in the view, and boxes fixed to the view are in the document.
    return holder.kind == Kind::Scroller && group == PageScene::documentGroup ? inherited : group;
}

unsigned PageSceneBuilder::groupForChildren(const TextureMapperLayer& layer, const TransformationMatrix& transform, const FloatRect& box, const FloatPoint& scrollPosition, const Place& place)
{
    auto [scroller, isBox] = m_scrollers.get(&layer);
    if (!scroller)
        return place.group;
    // A mask around the box would move with its contents.
    const bool pinned = place.mask >= 0;
    // Layers of one box can be in several places.
    auto index = m_scene.groups.findIf([&](auto& other) { return other.scroller == scroller && other.parent == place.group && other.pinned == pinned; });
    if (index == notFound) {
        index = m_scene.groups.size();
        m_scene.groups.append({ .kind = PageScene::Group::Kind::Scroller, .parent = place.group, .scroller = scroller, .scrollPosition = scrollPosition, .pinned = pinned });
    }
    if (isBox && transform.isAffine())
        m_scene.scrollerBoxes.append({ transform.mapRect(box), static_cast<unsigned>(m_scene.quads.size()), static_cast<unsigned>(index), place.clip });
    return index;
}

bool PageSceneBuilder::isNearView(const FloatRect& rect) const
{
    // Farther away than tiles are kept.
    FloatRect near(FloatPoint(), m_scene.viewSize);
    near.inflateX(near.width() * 2);
    near.inflateY(near.height() * 4);
    return near.intersects(rect);
}

void PageSceneBuilder::lacks(ASCIILiteral what, const TransformationMatrix& transform, const FloatRect& rect)
{
    if (m_unsupported.isNull() && (!transform.isAffine() || transform.mapRect(rect).intersects(FloatRect(FloatPoint(), m_scene.viewSize))))
        m_unsupported = what;
}

static void mapRect(const TransformationMatrix& transform, const FloatRect& rect, std::array<FloatPoint, 4>& points)
{
    points = { transform.mapPoint(rect.minXMinYCorner()), transform.mapPoint(rect.minXMaxYCorner()),
        transform.mapPoint(rect.maxXMinYCorner()), transform.mapPoint(rect.maxXMaxYCorner()) };
    if (transform.isIdentityOrTranslation()) {
        // Texels on pixels.
        FloatSize shift(std::round(points[0].x()) - points[0].x(), std::round(points[0].y()) - points[0].y());
        for (auto& point : points)
            point += shift;
    }
}

void PageSceneBuilder::addTexture(BitmapTexture& texture, const TransformationMatrix& transform, const FloatRect& rect, float opacity, bool blends, const Place& place)
{
    if (!transform.isAffine()) {
        lacks("a layer in perspective"_s, transform, rect);
        return;
    }
    if (!isNearView(transform.mapRect(rect)))
        return;
    PageScene::Quad quad;
    quad.texture = texture;
    mapRect(transform, rect, quad.points);
    quad.opacity = opacity;
    quad.blends = blends || opacity < 1 || place.mask >= 0;
    quad.group = place.group;
    quad.clip = place.clip;
    quad.mask = place.mask;
    m_scene.quads.append(WTF::move(quad));
}

void PageSceneBuilder::addColor(const Color& color, const TransformationMatrix& transform, const FloatRect& rect, float opacity, const Place& place)
{
    if (!color.isVisible() || rect.isEmpty())
        return;
    if (!transform.isAffine()) {
        lacks("a layer in perspective"_s, transform, rect);
        return;
    }
    if (!isNearView(transform.mapRect(rect)))
        return;
    auto components = color.toColorTypeLossy<SRGBA<float>>().resolved();
    float alpha = components.alpha * opacity;
    PageScene::Quad quad;
    quad.color = { components.red * alpha, components.green * alpha, components.blue * alpha, alpha };
    mapRect(transform, rect, quad.points);
    quad.opacity = 1;
    quad.blends = alpha < 1 || place.mask >= 0;
    quad.group = place.group;
    quad.clip = place.clip;
    quad.mask = place.mask;
    m_scene.quads.append(WTF::move(quad));
}

bool PageSceneBuilder::addHole(const TransformationMatrix& transform, const FloatRect& rect, float opacity, const Place& place)
{
    if (!m_scene.isOnFixedBox(place.group) || place.mask >= 0 || opacity < 1 || !transform.isAffine() || transform.b() || transform.c())
        return false;
    const FloatRect mapped = transform.mapRect(rect);
    for (int i = place.clip; i >= 0; i = m_scene.clips[i].parent) {
        auto& clip = m_scene.clips[i];
        // The box of the whole document cuts nothing off.
        if (clip.radius || (!m_scene.isOnFixedBox(clip.group) && !clip.rect.contains(mapped)))
            return false;
    }
    // The main thread puts the video there.
    for (unsigned group = place.group; group != PageScene::fixedGroup; group = m_scene.groups[group].parent) {
        for (auto& other : m_scene.groups)
            other.pinned |= other.scroller == m_scene.groups[group].scroller;
    }
    PageScene::Quad quad;
    mapRect(transform, rect, quad.points);
    quad.blends = false;
    quad.group = place.group;
    quad.clip = place.clip;
    m_scene.quads.append(WTF::move(quad));
    return true;
}

std::optional<int> PageSceneBuilder::addClip(const TransformationMatrix& transform, const FloatRoundedRect& rounded, unsigned group, int parent)
{
    auto& rect = rounded.rect();
    if (!transform.isAffine() || transform.b() || transform.c()) {
        lacks("a turned clip"_s, transform, rect);
        return parent;
    }
    FloatRect mapped = transform.mapRect(rect);
    if (mapped.isEmpty() || !isNearView(mapped))
        return std::nullopt;
    float radius = std::max({ rounded.radii().topLeft().width(), rounded.radii().topRight().width(), rounded.radii().bottomLeft().width(), rounded.radii().bottomRight().width() });
    if (radius) {
        auto& radii = rounded.radii();
        if (radii.topLeft() != radii.topRight() || radii.topLeft() != radii.bottomLeft() || radii.topLeft() != radii.bottomRight())
            lacks("a clip with different corners"_s, transform, rect);
        radius *= std::abs(transform.a());
    }
    m_scene.clips.append({ mapped, radius, group, parent });
    return m_scene.clips.size() - 1;
}

bool PageSceneBuilder::addMask(BitmapTexture& texture, const TransformationMatrix& transform, const FloatRect& rect, Place& place)
{
    if (!transform.isAffine() || place.mask >= 0)
        return false;
    auto toView = transform.toAffineTransform();
    toView.translate(rect.location());
    toView.scale(rect.size());
    auto toTexture = toView.inverse();
    if (!toTexture)
        return false;
    place.mask = m_scene.masks.size();
    m_scene.masks.append({ texture, *toTexture });
    return true;
}

} // namespace WebCore

#endif
