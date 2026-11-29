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
#include "../spectrogrampalette.h"
#include "spectrogramseriesrenderer.h"

#include <QQuickWindow>
#include <cmath>
#include "common/notifier.h"
#include "seriesfbo.h"
#include "../spectrogramplot.h"

using namespace Chart;

SpectrogramSeriesRenderer::SpectrogramSeriesRenderer() : FrequencyBasedSeriesRenderer(),
    m_min(0), m_mid(0), m_max(0),
    m_pointsPerOctave(0), m_timer(),
    m_indexBufferId(0), m_sourceSize(0)
{
}

void SpectrogramSeriesRenderer::init()
{
    m_program.addShaderFromSourceFile(QOpenGLShader::Vertex,
                                      m_openGL33CoreFunctions ? ":/spectrogram.vert" : ":/opengl2/logx.vert");
    m_program.addShaderFromSourceFile(QOpenGLShader::Fragment,
                                      m_openGL33CoreFunctions ? ":/spectrogram.frag" : ":/opengl2/color.frag");

    if (!m_program.link()) {
        emit Notifier::getInstance()->newMessage("SpectrogramSeriesRenderer", m_program.log());
    }
    m_matrixUniform = m_program.uniformLocation("matrix");

    if (!m_openGL33CoreFunctions) {
        m_positionAttribute = m_program.attributeLocation("position");
        m_colorUniform  = m_program.attributeLocation("color");
    }
}
void SpectrogramSeriesRenderer::synchronize(QQuickFramebufferObject *item)
{
    XYSeriesRenderer::synchronize(item);
    if (auto *plot = dynamic_cast<SpectrogramPlot *>(m_item ? m_item->parent() : nullptr)) {
        if (
            m_pointsPerOctave != plot->pointsPerOctave() ||
            m_sourceSize != m_source->frequencyDomainSize()
        ) {
            m_refreshBuffers = true;
            history.clear();
            m_vertices.clear();
        }
        m_sourceSize = m_source->frequencyDomainSize();
        m_pointsPerOctave = plot->pointsPerOctave();
        m_min = plot->min();
        m_mid = plot->mid();
        m_max = plot->max();
        m_colorScheme = plot->colorScheme();
        m_autoRange = plot->autoRange();
        m_autoSpan = plot->autoSpan();
        m_timeSmoothing = plot->timeSmoothing();
        m_active = plot->active();
    }
}

void SpectrogramSeriesRenderer::updateMatrix()
{
    m_matrix = {};
    m_matrix.ortho(0, 1, m_yMax, m_yMin, -1, 1);
    m_matrix.scale(1  / logf(m_xMax / m_xMin), 1.0f, 1.0f);
    m_matrix.translate(-1 * logf(m_xMin), 0);
}
void SpectrogramSeriesRenderer::renderSeries()
{
    if (!m_source->active() || !m_source->frequencyDomainSize())
        return;

    constexpr float floor = -140.f;

    historyRow row;
    row.time = static_cast<int>(m_timer.restart());
    row.data.reserve(m_pointsPerOctave * 11);
    float value = 0.f;
    float rowPeak = -1000.f;
    m_smoothing.begin(row.time / 1000.f, m_timeSmoothing / 1000.f);
    auto accumalte = [m_source = m_source, &value] (const unsigned int &i) {
        if (i == 0) {
            return ;
        }

        const float level = m_source->rawModule(i);
        value += level * level;
    };
    auto collected = [&] (const float & start, const float & end, const unsigned int &) {
        value = 10 * log10f(m_smoothing.next(value)) + LEVEL_NORMALIZATION;
        if (!std::isfinite(value) || value < floor) {
            value = floor;
        }
        if (value > rowPeak) {
            rowPeak = value;
        }
        // keep the level: colours are worked out when drawing, so every row uses
        // the current range and the GPU can blend levels rather than colours
        row.data.push_back({(start + end) / 2.f, value, 0.f, 0.f, 0.f});
        value = 0;
    };

    if (m_active) {
        iterate(m_pointsPerOctave, accumalte, collected);
        m_smoothing.end();

        m_autoLevels.update(rowPeak, row.time / 1000.f);
        history.push_back(std::move(row));
        if (history.size() > MAX_HISTORY) {
            history.pop_front();
        }
    }
    if (history.empty()) {
        return;
    }

    int levelMin = m_min, levelMid = m_mid, levelMax = m_max;
    if (m_autoRange) {
        m_autoLevels.thresholds(static_cast<float>(m_autoSpan), levelMin, levelMid, levelMax);
    }

    const std::size_t rowSize = history.back().data.size();
    const std::size_t maxBufferSize = MAX_HISTORY * rowSize * 6;
    const std::size_t maxIndicesCount = MAX_HISTORY * (2 * rowSize + 2);
    if (m_vertices.size() != maxBufferSize) {
        m_vertices.resize(maxBufferSize);
        m_refreshBuffers = true;
    }
    if (m_indices.size() != maxIndicesCount) {
        m_indices.resize(maxIndicesCount);
        m_refreshBuffers = true;
    }

    unsigned int verticiesCount = 0, indicesCount = 0;
    SpectrogramPalette::buildMesh(history, levelMin, levelMid, levelMax, m_colorScheme,
                                  m_vertices.data(), m_vertices.size(), m_indices.data(), m_indices.size(),
                                  verticiesCount, indicesCount);
    if (!indicesCount) {
        return;
    }

    m_program.setUniformValue(m_matrixUniform, m_matrix);

    if (m_openGL33CoreFunctions) {
        if (m_refreshBuffers) {
            if (m_vertexBufferId) {
                m_openGL33CoreFunctions->glDeleteBuffers(1, &m_vertexBufferId);
                m_openGL33CoreFunctions->glDeleteBuffers(1, &m_indexBufferId);
                m_openGL33CoreFunctions->glDeleteVertexArrays(1, &m_vertexArrayId);
            }
            m_openGL33CoreFunctions->glGenBuffers(1, &m_vertexBufferId);
            m_openGL33CoreFunctions->glGenVertexArrays(1, &m_vertexArrayId);
            m_openGL33CoreFunctions->glGenBuffers(1, &m_indexBufferId);
        }

        m_openGL33CoreFunctions->glBindVertexArray(m_vertexArrayId);
        m_openGL33CoreFunctions->glBindBuffer(GL_ARRAY_BUFFER, m_vertexBufferId);
        m_openGL33CoreFunctions->glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m_indexBufferId);

        if (m_refreshBuffers) {
            m_openGL33CoreFunctions->glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(GLuint) * maxIndicesCount, nullptr,
                                                  GL_DYNAMIC_DRAW);
            m_openGL33CoreFunctions->glBufferData(GL_ARRAY_BUFFER, sizeof(GLfloat) * maxBufferSize, nullptr, GL_DYNAMIC_DRAW);
            m_openGL33CoreFunctions->glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 6 * sizeof(GLfloat),
                                                           reinterpret_cast<const void *>(0));
            m_openGL33CoreFunctions->glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, 6 * sizeof(GLfloat),
                                                           reinterpret_cast<const void *>(2 * sizeof(GLfloat)));
        }
        m_openGL33CoreFunctions->glBufferSubData(GL_ELEMENT_ARRAY_BUFFER, 0, sizeof(GLuint) * indicesCount,
                                                 m_indices.data());
        m_openGL33CoreFunctions->glBufferSubData(GL_ARRAY_BUFFER, 0, 6 * sizeof(GLfloat) * verticiesCount, m_vertices.data());

        m_openGL33CoreFunctions->glEnableVertexAttribArray(0);
        m_openGL33CoreFunctions->glEnableVertexAttribArray(1);
        m_openGL33CoreFunctions->glDrawElements(GL_TRIANGLE_STRIP, indicesCount, GL_UNSIGNED_INT, 0);
        m_openGL33CoreFunctions->glDisableVertexAttribArray(1);
        m_openGL33CoreFunctions->glDisableVertexAttribArray(0);

        m_refreshBuffers = false;
    } else {
        // old OpenGL: no palette shader, so put the colours in the vertices
        for (unsigned int v = 0; v < verticiesCount; ++v) {
            float *vertex = &m_vertices[v * 6];
            const float position = vertex[2], fade = vertex[3];
            const float mid = static_cast<float>(levelMid), min = static_cast<float>(levelMin);
            const float level = position < 1.f ? min + position * (mid - min)
                                               : mid + (position - 1.f) * (static_cast<float>(levelMax) - mid);
            auto c = SpectrogramPalette::color(level, min, mid, static_cast<float>(levelMax), m_colorScheme);
            if (position <= -fade) {
                c.a = 0.f;
            }
            vertex[2] = c.r;
            vertex[3] = c.g;
            vertex[4] = c.b;
            vertex[5] = c.a;
        }
        m_openGLFunctions->glVertexAttribPointer(static_cast<GLuint>(m_positionAttribute), 2,
                                                 GL_FLOAT, GL_FALSE, LINE_VERTEX_SIZE * sizeof(GLfloat),
                                                 static_cast<const void *>(m_vertices.data()));
        m_openGLFunctions->glVertexAttribPointer(static_cast<GLuint>(m_colorUniform), 4,
                                                 GL_FLOAT, GL_FALSE, LINE_VERTEX_SIZE * sizeof(GLfloat),
                                                 static_cast<const void *>(&m_vertices[2]));

        m_openGLFunctions->glEnableVertexAttribArray(0);
        m_openGLFunctions->glEnableVertexAttribArray(1);
        m_openGLFunctions->glDrawElements(GL_TRIANGLE_STRIP, indicesCount, GL_UNSIGNED_INT, m_indices.data());
        m_openGLFunctions->glDisableVertexAttribArray(1);
        m_openGLFunctions->glDisableVertexAttribArray(0);
    }
}
