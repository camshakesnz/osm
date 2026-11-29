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
#version 330

#ifdef GL_ES
precision mediump float;
#endif

// x: where the level sits on the palette (0 = min, 1 = mid, 2 = max)
// y: how far below 0 it fades to nothing, z: 1 for the classic colours
smooth in vec4 vertexColor;
out vec4 fragColor;

vec3 heat(float p)
{
    const vec3 navy   = vec3(0.02, 0.03, 0.32);
    const vec3 blue   = vec3(0.05, 0.18, 0.78);
    const vec3 green  = vec3(0.05, 0.60, 0.10);
    const vec3 yellow = vec3(0.82, 0.72, 0.04);
    const vec3 red    = vec3(0.90, 0.14, 0.04);
    const vec3 white  = vec3(1.00, 1.00, 1.00);
    if (p < 0.50) return mix(navy,   blue,   p / 0.50);
    if (p < 1.00) return mix(blue,   green,  (p - 0.50) / 0.50);
    if (p < 1.35) return mix(green,  yellow, (p - 1.00) / 0.35);
    if (p < 1.65) return mix(yellow, red,    (p - 1.35) / 0.30);
    return mix(red, white, clamp((p - 1.65) / 0.35, 0.0, 1.0));
}

vec3 classic(float p)
{
    const vec3 blue  = vec3(0.129, 0.588, 0.953);
    const vec3 green = vec3(0.545, 0.765, 0.290);
    const vec3 red   = vec3(0.957, 0.263, 0.212);
    if (p < 1.0) return mix(blue, green, p);
    return mix(green, red, clamp(p - 1.0, 0.0, 1.0));
}

void main()
{
    float p = min(vertexColor.x, 2.0);
    float fade = max(vertexColor.y, 0.001);
    float alpha = p < 0.0 ? clamp(1.0 + p / fade, 0.0, 1.0) : 1.0;
    vec3 c = vertexColor.z > 0.5 ? classic(max(p, 0.0)) : heat(max(p, 0.0));
    fragColor = vec4(c, alpha);
}
