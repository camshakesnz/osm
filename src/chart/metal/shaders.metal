/**
 *  OSM
 *  Copyright (C) 2021  Pavel Smokotnin

 *  This program is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, either version 3 of the License, or
 *  (at your option) any later version.

 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.

 *  You should have received a copy of the GNU General Public License
 *  along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#include <metal_stdlib>
#include <simd/simd.h>
using namespace metal;

struct LineVertexIn {
    float2 position [[ attribute(0) ]];
    float2 second   [[ attribute(1) ]];
    float direction [[ attribute(2) ]];
};

struct VertexIn {
    float2 position [[ attribute(0) ]];
};

struct VertexColorIn {
    float2 position [[ attribute(0) ]];
    float4 color [[ attribute(1) ]];
};

struct VertexOut {
    float4 position [[position]];
    float alpha;
};

struct VertexColorOut {
    float4 position [[position]];
    float4 color;
};

vertex VertexOut clearVertex()
{
    VertexOut out;
    return out;
};

vertex VertexOut lineVertex(
    const LineVertexIn vertexIn [[ stage_in ]],
    unsigned int vid [[vertex_id]],
    constant float4x4 &matrix [[buffer(1)]],
    constant float2 &size [[buffer(2)]],
    constant float &width  [[buffer(3)]]
)
{
    VertexOut out;
    out.alpha = abs(vertexIn.direction);
    uint8_t vertexId = vid % 6;

    float4 currentPoint = float4(
                              vertexIn.position.x,
                              vertexIn.position.y,
                              0,
                              1) * matrix;

    float4 secondPoint = float4(
                             vertexIn.second.x,
                             vertexIn.second.y,
                             0,
                             1) * matrix;

    float2 direction = secondPoint.xy - currentPoint.xy;
    if (vertexIn.direction < 0) {
        direction *= -1;
    }
    direction.x *= size.x;
    direction.y *= size.y;
    direction = normalize(direction);
    direction *= (-2.0 * (vid % 2) + 1.0) * width;

    float2 norm = float2(-direction.y, direction.x);

    direction.x /= size.x;
    direction.y /= size.y;
    norm.x /= size.x;
    norm.y /= size.y;

    float2 offset = norm + (vertexId == 0 || vertexId == 5 ? -1 : 1) * direction;
    currentPoint.xy += offset;

    out.position = currentPoint;
    return out;
}

vertex VertexOut logVertex(
    const VertexIn vertexIn [[ stage_in ]],
    unsigned int vid [[vertex_id]],
    constant float4x4 &matrix [[buffer(1)]]
)
{
    VertexOut out;
    out.alpha = 1.0;

    float4 currentPoint = float4(
                              log(vertexIn.position.x),
                              vertexIn.position.y,
                              0,
                              1) * matrix;

    out.position = currentPoint;
    return out;
}

vertex VertexColorOut logColorVertex(
    const VertexColorIn vertexIn [[ stage_in ]],
    unsigned int vid [[vertex_id]],
    constant float4x4 &matrix [[buffer(1)]]
)
{
    VertexColorOut out;
    out.color = vertexIn.color;
    out.position = float4(
                       log(vertexIn.position.x),
                       vertexIn.position.y,
                       0,
                       1) * matrix;
    return out;
}

vertex VertexOut logLineVertex(
    const LineVertexIn vertexIn [[ stage_in ]],
    unsigned int vid [[vertex_id]],
    constant float4x4 &matrix [[buffer(1)]],
    constant float2 &size [[buffer(2)]],
    constant float &width  [[buffer(3)]]
)
{
    VertexOut out;
    out.alpha = abs(vertexIn.direction);
    uint8_t vertexId = vid % 6;

    float4 currentPoint = float4(
                              log(vertexIn.position.x),
                              vertexIn.position.y,
                              0,
                              1) * matrix;

    float4 secondPoint = float4(
                             log(vertexIn.second.x),
                             vertexIn.second.y,
                             0,
                             1) * matrix;

    float2 direction = secondPoint.xy - currentPoint.xy;
    if (vertexIn.direction < 0) {
        direction *= -1;
    }
    direction.x *= size.x;
    direction.y *= size.y;
    direction = normalize(direction);
    direction *= (-2.0 * (vid % 2) + 1.0) * width;

    float2 norm = float2(-direction.y, direction.x);

    direction.x /= size.x;
    direction.y /= size.y;
    norm.x /= size.x;
    norm.y /= size.y;

    float2 offset = norm + (vertexId == 0 || vertexId == 5 ? -1 : 1) * direction;
    currentPoint.xy += offset;

    out.position = currentPoint;
    return out;
}

fragment float4 fillColor (
    constant float4 &color [[buffer(1)]],
    VertexOut in [[stage_in]]
)
{
    float4 pointColor = color;
    pointColor.a = in.alpha;
    return pointColor;
}

fragment float4 fillPointColor (
    VertexColorOut in [[stage_in]]
)
{
    return in.color;
}

// spectrogram: colour per pixel from the level's place on the palette
// (x: 0 = min, 1 = mid, 2 = max; y: fade below 0; z: 1 = classic colours)
static float3 spectrogramHeat(float p)
{
    const float3 navy   = float3(0.02, 0.03, 0.32);
    const float3 blue   = float3(0.05, 0.18, 0.78);
    const float3 green  = float3(0.05, 0.60, 0.10);
    const float3 yellow = float3(0.82, 0.72, 0.04);
    const float3 red    = float3(0.90, 0.14, 0.04);
    const float3 white  = float3(1.00, 1.00, 1.00);
    if (p < 0.50) return mix(navy,   blue,   p / 0.50);
    if (p < 1.00) return mix(blue,   green,  (p - 0.50) / 0.50);
    if (p < 1.35) return mix(green,  yellow, (p - 1.00) / 0.35);
    if (p < 1.65) return mix(yellow, red,    (p - 1.35) / 0.30);
    return mix(red, white, clamp((p - 1.65) / 0.35, 0.0, 1.0));
}

static float3 spectrogramClassic(float p)
{
    const float3 blue  = float3(0.129, 0.588, 0.953);
    const float3 green = float3(0.545, 0.765, 0.290);
    const float3 red   = float3(0.957, 0.263, 0.212);
    if (p < 1.0) return mix(blue, green, p);
    return mix(green, red, clamp(p - 1.0, 0.0, 1.0));
}

fragment float4 spectrogramColor (
    VertexColorOut in [[stage_in]]
)
{
    float p = min(in.color.x, 2.0);
    float fade = max(in.color.y, 0.001);
    float alpha = p < 0.0 ? clamp(1.0 + p / fade, 0.0, 1.0) : 1.0;
    float3 c = in.color.z > 0.5 ? spectrogramClassic(max(p, 0.0)) : spectrogramHeat(max(p, 0.0));
    return float4(c, alpha);
}
