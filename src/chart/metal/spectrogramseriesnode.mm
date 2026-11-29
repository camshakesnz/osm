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
#include "spectrogramseriesnode.h"
#include "../spectrogramplot.h"
#include <Metal/Metal.h>

namespace Chart {

#define id_cast(T, t) static_cast<id<T>>(t)

SpectrogramSeriesNode::SpectrogramSeriesNode(QQuickItem *item) : XYSeriesNode(item),
    m_history(), m_refreshBuffers(true),
    m_min(0), m_mid(0), m_max(0), m_pointsPerOctave(0), m_sourceSize(0),
    m_timer(),
    m_pipeline(nullptr), m_indiciesBuffer(nullptr)
{
    connect(source().get(), &Abstract::Source::readyRead, this, &SpectrogramSeriesNode::updateHistory);
}

SpectrogramSeriesNode::~SpectrogramSeriesNode()
{
    [id_cast(MTLRenderPipelineState, m_pipeline) release];
}

void SpectrogramSeriesNode::initRender()
{
    auto library = id_cast(MTLLibrary, m_library);
    auto vertexProgram = [library newFunctionWithName:@"logColorVertex" ];
    auto fragmentProgram = [library newFunctionWithName:@"spectrogramColor" ];

    MTLVertexDescriptor *inputLayout = [MTLVertexDescriptor vertexDescriptor];
    inputLayout.attributes[0].format = MTLVertexFormatFloat2;
    inputLayout.attributes[0].offset = 0;
    inputLayout.attributes[0].bufferIndex = 0;

    inputLayout.attributes[1].format = MTLVertexFormatFloat4;
    inputLayout.attributes[1].offset = 2 * sizeof(float);
    inputLayout.attributes[1].bufferIndex = 0;
    inputLayout.layouts[0].stride = 6 * sizeof(float);

    auto pipelineStateDescriptor = static_cast<MTLRenderPipelineDescriptor *>(allocPipelineStateDescriptor());
    pipelineStateDescriptor.vertexDescriptor = inputLayout;
    pipelineStateDescriptor.vertexFunction = vertexProgram;
    pipelineStateDescriptor.fragmentFunction = fragmentProgram;

    NSError *error = nil;
    m_pipeline = [
                     id_cast(MTLDevice, m_device)
                     newRenderPipelineStateWithDescriptor: pipelineStateDescriptor
                     error: &error];

    if (!m_pipeline) {
        const QString msg = QString::fromNSString(error.localizedDescription);
        qDebug() << "Failed to create render pipeline state: %s", qPrintable(msg);
        plot()->setRendererError("Failed to create render pipeline state " + msg);
        m_pipeline = nullptr;
        return;
    }

    [pipelineStateDescriptor release];

    m_matrixBuffer = [
                         id_cast(MTLDevice, m_device)
                         newBufferWithLength: 16 * sizeof(float)
                         options: MTLResourceStorageModeShared
                     ];
}

void SpectrogramSeriesNode::synchronizeSeries()
{
    if (!m_source) {
        return;
    }
    synchronizeMatrix();
    if (auto *spectrogramPlot = dynamic_cast<SpectrogramPlot *>(plot())) {
        if (
            m_pointsPerOctave != spectrogramPlot->pointsPerOctave() ||
            m_sourceSize != m_source->frequencyDomainSize()
        ) {
            m_refreshBuffers = true;
            m_history.clear();
        }
        m_sourceSize = m_source->frequencyDomainSize();
        m_pointsPerOctave = spectrogramPlot->pointsPerOctave();
        m_min = spectrogramPlot->min();
        m_mid = spectrogramPlot->mid();
        m_max = spectrogramPlot->max();
        m_colorScheme = spectrogramPlot->colorScheme();
        m_autoRange = spectrogramPlot->autoRange();
        m_autoSpan = spectrogramPlot->autoSpan();
        m_timeSmoothing = spectrogramPlot->timeSmoothing();
        m_plotActive = spectrogramPlot->active();
    }
}

void SpectrogramSeriesNode::updateHistory()
{
    //QSGRenderThread
    Q_ASSERT(thread() == QThread::currentThread());

    constexpr float floor = -140.f;

    std::lock_guard guard(m_active);
    historyRow row;
    row.time = static_cast<int>(m_timer.restart());
    row.data.reserve(m_pointsPerOctave * 11);
    float value = 0.f;
    float rowPeak = -1000.f;
    m_smoothing.begin(row.time / 1000.f, m_timeSmoothing / 1000.f);
    auto accumalte = [this, &value] (const unsigned int &i) {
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
        // keep the level: colours are worked out when drawing
        row.data.push_back({(start + end) / 2.f, value, 0.f, 0.f, 0.f});
        value = 0;
    };

    if (m_plotActive) {
        // the measurement thread writes this data: read it under its lock
        m_source->lock();
        iterate(m_pointsPerOctave, accumalte, collected);
        m_source->unlock();
        m_smoothing.end();
        ++m_historySerial;

        m_autoLevels.update(rowPeak, row.time / 1000.f);
        m_history.push_back(std::move(row));
        if (m_history.size() > MAX_HISTORY) {
            m_history.pop_front();
        }
    }
}

void SpectrogramSeriesNode::renderSeries()
{
    if (!m_pipeline) {
        return;
    }
    if (!m_source->frequencyDomainSize() || m_history.empty() || !m_pointsPerOctave) {
        clearRender();
        return;
    }

    // nothing new since the last frame: draw the mesh already in the buffers
    const bool reuse = !m_refreshBuffers && m_builtSerial == m_historySerial &&
                       m_vertexBuffer && m_indiciesBuffer && m_builtIndices > 0;
    if (reuse) {
        void *matrix_ptr = [id_cast(MTLBuffer, m_matrixBuffer) contents];
        if (matrix_ptr) {
            m_matrix.copyDataTo(static_cast<float *>(matrix_ptr));
        }
        auto encoder = id_cast(MTLRenderCommandEncoder, commandEncoder());
        [encoder setVertexBuffer: id_cast(MTLBuffer, m_vertexBuffer) offset: 0 atIndex: 0];
        [encoder setVertexBuffer: id_cast(MTLBuffer, m_matrixBuffer) offset: 0 atIndex: 1];
        [encoder setRenderPipelineState: id_cast(MTLRenderPipelineState, m_pipeline)];
        [encoder drawIndexedPrimitives: MTLPrimitiveTypeTriangleStrip
                 indexCount: m_builtIndices
                 indexType: MTLIndexTypeUInt32
                 indexBuffer: id_cast(MTLBuffer, m_indiciesBuffer)
                 indexBufferOffset: 0
                ];
        [encoder endEncoding];
        return;
    }

    if (m_refreshBuffers) {
        [id_cast(MTLBuffer, m_vertexBuffer) release];
        [id_cast(MTLBuffer, m_indiciesBuffer) release];
        m_vertexBuffer = m_indiciesBuffer = nullptr;
    }
    const std::size_t rowSize = m_history.back().data.size();
    const unsigned int maxBufferSize = static_cast<unsigned int>(MAX_HISTORY * rowSize * 6);
    const unsigned int maxIndicesCount = static_cast<unsigned int>(MAX_HISTORY * (2 * rowSize + 2));
    if (!maxBufferSize) {
        clearRender();
        return;
    }
    float *vertex_ptr = vertexBuffer(maxBufferSize);

    if ([id_cast(MTLBuffer, m_indiciesBuffer) length] != maxIndicesCount * sizeof(unsigned int)) {
        [id_cast(MTLBuffer, m_indiciesBuffer) release];
        m_indiciesBuffer = [
                               id_cast(MTLDevice, m_device)
                               newBufferWithLength: maxIndicesCount * sizeof(unsigned int)
                               options: MTLResourceStorageModeShared
                           ];
    }
    auto *indicies_ptr = static_cast<unsigned int *>([id_cast(MTLBuffer, m_indiciesBuffer) contents]);
    if (!indicies_ptr || !vertex_ptr) {
        m_refreshBuffers = true;
        return;
    }

    int levelMin = m_min, levelMid = m_mid, levelMax = m_max;
    if (m_autoRange) {
        m_autoLevels.thresholds(static_cast<float>(m_autoSpan), levelMin, levelMid, levelMax);
    }
    unsigned int verticiesCount = 0, indicesCount = 0;
    SpectrogramPalette::buildMesh(m_history, levelMin, levelMid, levelMax, m_colorScheme,
                                  vertex_ptr, maxBufferSize, indicies_ptr, maxIndicesCount,
                                  verticiesCount, indicesCount);
    if (!indicesCount) {
        clearRender();
        return;
    }

    void *matrix_ptr = [id_cast(MTLBuffer, m_matrixBuffer) contents];
    if (matrix_ptr) {
        m_matrix.copyDataTo(static_cast<float *>(matrix_ptr));
    }

    auto encoder = id_cast(MTLRenderCommandEncoder, commandEncoder());
    [encoder setVertexBuffer: id_cast(MTLBuffer, m_vertexBuffer) offset: 0 atIndex: 0];
    [encoder setVertexBuffer: id_cast(MTLBuffer, m_matrixBuffer) offset: 0 atIndex: 1];
    [encoder setRenderPipelineState: id_cast(MTLRenderPipelineState, m_pipeline)];
    [encoder drawIndexedPrimitives: MTLPrimitiveTypeTriangleStrip
             indexCount: indicesCount
             indexType: MTLIndexTypeUInt32
             indexBuffer: id_cast(MTLBuffer, m_indiciesBuffer)
             indexBufferOffset: 0
            ];

    [encoder endEncoding];
    m_refreshBuffers = false;
    m_builtSerial = m_historySerial;
    m_builtIndices = indicesCount;
}

void SpectrogramSeriesNode::updateMatrix()
{
    m_matrix = {};
    m_matrix.ortho(0, 1, m_yMin, m_yMax, -1, 1);
    m_matrix.scale(1  / logf(m_xMax / m_xMin), 1.0f, 1.0f);
    m_matrix.translate(-1 * logf(m_xMin), 0);
}

const Shared::Source &SpectrogramSeriesNode::source() const
{
    return m_source;
}

} // namespace chart
