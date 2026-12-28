/* Copyright (C) 2026 The symbian-webkit authors. All rights reserved.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include "config.h"
#include "PageScene.h"

#if OS(SYMBIAN) && USE(TEXTURE_MAPPER)

#include "TextureMapperLayer.h"
#include "TransformationMatrix.h"

namespace WebCore {

FloatSize PageScene::groupOffset(unsigned index, const IntPoint& position) const
{
    auto& group = groups[index];
    FloatSize moved = scrollPosition - position;
    switch (group.kind) {
    case Group::Kind::Document:
        return moved;
    case Group::Kind::Fixed:
        return { };
    case Group::Kind::Sticky: {
        FloatRect rect = constrainingRect;
        rect.move(-moved.width() / scale, -moved.height() / scale);
        FloatSize change = group.constraints.computeStickyOffset(rect) - group.offset;
        return moved + FloatSize(std::round(change.width() * scale), std::round(change.height() * scale));
    }
    }
    return { };
}

bool PageScene::looksLike(const PageScene& other) const
{
    return viewSize == other.viewSize && scale == other.scale && scrollPosition == other.scrollPosition && background == other.background && quads == other.quads && masks == other.masks && clips == other.clips && groups == other.groups;
}

void PageSceneBuilder::setGroup(const TextureMapperLayer& layer, unsigned group)
{
    m_groups.set(&layer, group + 1);
}

unsigned PageSceneBuilder::addStickyGroup(const StickyPositionViewportConstraints& constraints)
{
    m_scene.groups.append({ PageScene::Group::Kind::Sticky, constraints, constraints.computeStickyOffset(m_scene.constrainingRect) });
    return m_scene.groups.size() - 1;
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
    if (place.group != PageScene::fixedGroup || place.mask >= 0 || opacity < 1 || !transform.isAffine() || transform.b() || transform.c())
        return false;
    const FloatRect mapped = transform.mapRect(rect);
    for (int i = place.clip; i >= 0; i = m_scene.clips[i].parent) {
        auto& clip = m_scene.clips[i];
        // The box of the whole document cuts nothing off.
        if (clip.radius || (clip.group != PageScene::fixedGroup && !clip.rect.contains(mapped)))
            return false;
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
