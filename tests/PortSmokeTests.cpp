#include "../SensorMainWindow.h"
#include "../AppEdition.h"
#include "../LanguageManager.h"
#include "../RuntimeDiscovery.h"
#include "../TactileDockWidget.h"
#include "../RenderingSettings.h"
#include "RvDeviceFixture.h"
#include "MotionTests.h"
#include "../sensors/DepthColorScale.h"
#include "../sensors/DepthMapWidget.h"
#include "../sensors/MeasurementCaptureDialog.h"
#include "../sensors/PointCloudColorScale.h"
#include "../sensors/RvAssistDepth.h"
#include "../sensors/RvAssistFusion.h"
#include "../sensors/RvCameraView.h"
#include "../sensors/RvCameraStream.h"
#include "../sensors/RtspCameraPage.h"
#include "../sensors/RvDepthDiagnostic.h"
#include "../sensors/RvDepthCoverage.h"
#include "../sensors/RvDepthView.h"
#include "../sensors/RvDeviceManagerDialog.h"
#include "../sensors/RvPointCloudWidget.h"
#include "../sensors/SceneInstanceBuffer.h"
#include "../sensors/DepthSdkClient.h"
#include "../sensors/RvPointCloudCanvas.h"
#include "../sensors/TactileCanvas.h"
#include "../sensors/shared/TactileGlyphs.h"
#include "../sensors/TactileGloveCanvas.h"
#include "../sensors/TactileGloveWidget.h"
#include "TactileGloveSdkTests.h"
#include "../sensors/shared/TactileProjection.h"
#include "../sensors/TactileSceneAdapter.h"
#include "../sensors/RvCaptureCalibration.h"
#include "../sensors/RvTunerWidget.h"
#include <QApplication>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QInputDialog>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <QtCore/qscopeguard.h>
#include <optional>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QProgressBar>
#include <QScrollArea>
#include <QScrollBar>
#include <QSpinBox>
#include <QSplitter>
#include <QSettings>
#include <QSlider>
#include <QTableWidget>
#include <QToolButton>
#include <QSet>
#include <QTextStream>
#include <QThread>
#include <QTimer>
#include <QToolBar>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QVector2D>
#include <QtEndian>
#include <algorithm>
#include <cstring>
#include <functional>
#include <limits>

namespace {
void settle(int milliseconds){QElapsedTimer timer;timer.start();while(timer.elapsed()<milliseconds){QApplication::processEvents();QThread::msleep(5);}}

void dragGlove(TactileGloveCanvas *scene, const QPoint &displacement, Qt::MouseButton button = Qt::LeftButton)
{
    const QPoint start = scene->rect().center();
    const QPoint end = start + displacement;
    QMouseEvent press(QEvent::MouseButtonPress, start, scene->mapToGlobal(start), button, button, Qt::NoModifier);
    QMouseEvent move(QEvent::MouseMove, end, scene->mapToGlobal(end), Qt::NoButton, button, Qt::NoModifier);
    QMouseEvent release(QEvent::MouseButtonRelease, end, scene->mapToGlobal(end), button, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(scene, &press);
    QApplication::sendEvent(scene, &move);
    QApplication::sendEvent(scene, &release);
}

void sendGloveMouse(TactileGloveCanvas &view, QEvent::Type type, QPointF pos)
{
    const auto global = view.mapToGlobal(pos.toPoint());
    QMouseEvent event(type, pos, global, Qt::LeftButton,
                      type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&view, &event);
}

void clickGlove(TactileGloveCanvas &view, QPointF pos, bool twice = false)
{
    sendGloveMouse(view, QEvent::MouseButtonPress, pos);
    sendGloveMouse(view, QEvent::MouseButtonRelease, pos);
    if (twice) {
        sendGloveMouse(view, QEvent::MouseButtonDblClick, pos);
        sendGloveMouse(view, QEvent::MouseButtonRelease, pos);
    }
}

bool gloveInterpolatesOriginalReadings()
{
    using namespace tactileGlove;
    ArrayReadings raw{}, baseline{};
    for (int i=0; i<WireSlots; ++i) { raw[i]={i*100.,-i*50.,double(i-5)}; baseline[i]={100,-50,10}; }
    for (int region : {0,1,4,ThumbPalm,LittlePalm}) {
        const auto &layout=patchLayout(region);
        for (int i=0; i<layout.sites.size(); ++i) {
            PointWeights w;
            const auto expected=samplePoint(region,raw,i);
            if (!layout.weightsAt(layout.sites[i].uv,w)) return false;
            const auto actual=w.apply(raw);
            if (std::max({std::abs(actual.x-expected.x),std::abs(actual.y-expected.y),std::abs(actual.z-expected.z)})>.001
                || (i<layout.nativeCount && !tactile::sameForce(raw[i],samplePoint(region,raw,i)))) return false;
        }
        if (region != 0 && region < FingerRegions) {
            QVector<LayoutSite> top;
            for (const auto &site : layout.sites)
                if (std::abs(site.uv.y()-1.f) < 1e-6f) top.append(site);
            std::sort(top.begin(), top.end(), [](const auto &a, const auto &b) { return a.uv.x()<b.uv.x(); });
            const int count = region == 1 ? 3 : 4;
            if (top.size() != count) return false;
            for (int i=0; i<count; ++i) {
                const double t = double(i)/(count-1);
                const auto value=top[i].source.apply(raw);
                if (std::abs(top[i].uv.x()-(.25+.5*t))>.0001 || std::abs(value.x-100*t)>.0001
                    || std::abs(value.y+50*t)>.0001 || std::abs(value.z-(t-5))>.0001) return false;
            }
        }
    }
    const auto &small = patchLayout(0);
    PointWeights edge;
    return !small.weightsAt({0, .9f}, edge) && !small.weightsAt({0, .1f}, edge)
        && small.weightsAt({0, .9f}, edge, true) && tactile::sameForce(edge.apply(raw), raw[0])
        && small.weightsAt({0, .1f}, edge, true) && tactile::sameForce(edge.apply(raw), raw[4])
        && small.sites.size()==28 && tactile::sameForce(samplePoint(0,raw,8),{50,-25,-4.5})
        && tactile::sameForce(displayPointForce(0,raw,baseline,8,150),{0,0,-14.5})
        && tactile::sameForce(displayPointForce(1,raw,raw,25,0),{});
}

bool gloveStandardRowsAndTipShoulders()
{
    using namespace tactileGlove;
    if (patchLayout(1).nativeCount != 26 || patchLayout(1).sites.size() != 46 ||
        patchLayout(4).nativeCount != 18 || patchLayout(4).sites.size() != 58) return false;
    const auto &small = patchLayout(0);
    for (int row = 0; row < 4; ++row) {
        for (int col = 0; col < 7; ++col) {
            const QVector2D expected(col / 6.f, .8f - .2f * row);
            const bool physical = (row == 0 || row == 3) && col % 2 == 0;
            int count = 0;
            for (int i = 0; i < small.sites.size(); ++i) {
                if ((small.sites[i].uv - expected).lengthSquared() > 1e-8f) continue;
                if ((i < small.nativeCount) != physical) return false;
                ++count;
            }
            if (count != 1) return false;
        }
    }
    for (int region : {1, 4}) {
        const auto &layout = patchLayout(region);
        ArrayReadings positions{};
        for (int i = 0; i < layout.nativeCount; ++i)
            positions[i] = {layout.sites[i].uv.x(), layout.sites[i].uv.y(), 1};
        for (int row = 66; row <= 112; ++row) {
            QVector2D previous;
            for (int col = -5; col <= 105; ++col) {
                const QVector2D uv(col / 100.f, row / 100.f);
                PointWeights weights;
                QVector2D offset;
                if (!layout.weightsAt(uv, weights, true, &offset)) return false;
                const auto v = weights.apply(positions);
                const QVector2D sampled(float(v.x), float(v.y));
                if (std::abs(v.z - 1) > .0001 || (sampled - (uv - offset)).length() > .0002f
                    || (col > -5 && (sampled - previous).length() > .0102f)) return false;
                previous = sampled;
            }
        }
    }
    return true;
}

bool gloveUsesLocalShearAxes()
{
    using namespace tactileGlove;
    for (const auto hand : {Hand::Left, Hand::Right}) {
        for (const auto &region : model(hand).regions) {
            const auto along = (region.footprint[20].position - region.footprint[0].position).toVector2D();
            const auto across = (region.footprint[4].position - region.footprint[0].position).toVector2D();
            for (int i = 0; i < patchLayout(region.index).nativeCount; ++i) {
                const auto &basis = region.tangents[i];
                const auto &normal = region.points[i].normal;
                if (std::abs(basis.x.lengthSquared() - 1) > 1e-4f || std::abs(basis.y.lengthSquared() - 1) > 1e-4f
                    || std::abs(QVector3D::dotProduct(basis.x, normal)) > 1e-4f
                    || std::abs(QVector3D::dotProduct(basis.y, normal)) > 1e-4f
                    || QVector2D::dotProduct(basis.y.toVector2D(), along) <= 0
                    || QVector2D::dotProduct(basis.x.toVector2D(), across) <= 0) return false;
            }
        }
    }
    // Two differently oriented taxels cancel in the centre tangent plane, even under unequal normal loads.
    Region patch;
    patch.tangents.resize(patchLayout(0).nativeCount);
    const float diagonal = std::sqrt(.5f);
    patch.tangents[patchLayout(patch.index).referencePoint] = {{1, 0, 0}, {0, 1, 0}};
    patch.tangents[0] = {{diagonal, 0, diagonal}, {0, 1, 0}};
    patch.tangents[1] = {{0, 1, 0}, {-1, 0, 0}};
    ArrayReadings values{};
    values[0] = {100, 40, 350};
    values[1] = {-40, 100 * diagonal, 650};
    const auto total = surfaceResultant(patch, values);
    return std::abs(total.x) < .001 && std::abs(total.y) < .001 && total.z == 1000;
}

bool gloveGapMatchesDisplayPitch(const tactileGlove::Region &lower, const tactileGlove::Region &upper,
                                 const QVector<QVector2D> &dots, bool interpolated)
{
    using namespace tactileGlove;
    const auto &lo = patchLayout(lower.index), &hi = patchLayout(upper.index);
    const int lastRow = hi.nativeCount - hi.rows.back();
    const auto a = lower.points[0].position.toVector2D();
    const auto b = lower.points[lo.rows.front()-1].position.toVector2D();
    const auto c = upper.points[hi.nativeCount-1].position.toVector2D();
    const auto d = upper.points[lastRow].position.toVector2D();
    const auto start = .5f*(a+b), end = .5f*(c+d);
    const auto previous = .5f*(lower.points[lo.rows[0]].position +
                               lower.points[lo.rows[0]+lo.rows[1]-1].position).toVector2D();
    const auto following = .5f*(upper.points[lastRow-1].position +
                                upper.points[lastRow-hi.rows[hi.rows.size()-2]].position).toVector2D();
    // Standard rows divide the 8-point patch's native pitch in thirds and either tip's in halves.
    const auto rowDivision = [interpolated](const PatchLayout &patch) {
        return interpolated ? (patch.rows.size() == 2 ? 3 : 2) : 1;
    };
    const auto displayColumns = [interpolated](const PatchLayout &patch, int physicalColumns) {
        return interpolated && patch.nativeCount != 26 ? 2 * physicalColumns - 1 : physicalColumns;
    };
    const int columnsA = displayColumns(lo, lo.rows.front()), columnsB = displayColumns(hi, hi.rows.back());
    const float pitchA = (previous-start).length()/rowDivision(lo), pitchB = (following-end).length()/rowDivision(hi);
    const float acrossA = (b-a).length()/(columnsA-1), acrossB = (c-d).length()/(columnsB-1);
    const auto cross = [](QVector2D x, QVector2D y) { return x.x()*y.y() - x.y()*y.x(); };
    const float side = cross(b-a,end-start)>0 ? 1.f : -1.f;
    QVector<QVector<QVector2D>> rows;
    for (const auto xy : dots) {
        // The two end lines exclude the patches and cap. The other two lines exclude the flanks.
        if (side*cross(b-a,xy-a)<=.001f || side*cross(d-c,xy-c)<=.001f ||
            side*cross(c-b,xy-b)<-.002f || side*cross(a-d,xy-d)<-.002f) return false;
        if (rows.isEmpty() || QVector2D::dotProduct(xy-rows.back().back(), b-a)<0)
            rows.append(QVector<QVector2D>{});
        rows.back().append(xy);
    }
    const int intervals = std::max(1, qRound((end-start).length()/(.5f*(pitchA+pitchB))));
    if (rows.size()!=intervals-1) return false;
    auto lastCenter=start;
    const auto validPitch = [&](float distance) {
        return distance >= .65f*std::min(pitchA,pitchB) && distance <= 1.4f*std::max(pitchA,pitchB);
    };
    for (const auto &row : rows) {
        if (row.size()<std::min(columnsA,columnsB) || row.size()>std::max(columnsA,columnsB)) return false;
        const auto center=.5f*(row.front()+row.back());
        if (!validPitch((center-lastCenter).length())) return false;
        lastCenter=center;
        for (int i=1; i<row.size(); ++i) {
            const float pitch=(row[i]-row[i-1]).length();
            if (pitch<.8f*std::min(acrossA,acrossB) || pitch>1.25f*std::max(acrossA,acrossB)) return false;
        }
    }
    return validPitch((end-lastCenter).length());
}

bool gloveHeatmapWrapsArray(tactileGlove::Hand hand, int regionIndex, double &narrowest, double &widest, QTextStream &out)
{
    using namespace tactileGlove;
    const auto &mesh = model(hand);
    const auto &region = mesh.regions[regionIndex];
    const auto origin = region.footprint[12].position;
    const auto along = (region.footprint[22].position - region.footprint[2].position).toVector2D().normalized();
    const auto across = (region.footprint[14].position - region.footprint[10].position).toVector2D().normalized();
    QVector<QVector3D> ring;
    // Probe the actual mesh contour, including the palm, both side walls and the back.
    for (qsizetype face = 0; face < mesh.faceFingers.size(); ++face) {
        if (mesh.faceFingers[face] != fingerId(hand, region.finger)) continue;
        std::array<QVector3D, 2> ends;
        int count = 0;
        for (int i = 0; i < 3; ++i) {
            const auto a = mesh.vertices[mesh.indices[3 * face + i]], b = mesh.vertices[mesh.indices[3 * face + (i + 1) % 3]];
            const float da = QVector2D::dotProduct((a - origin).toVector2D(), along);
            const float db = QVector2D::dotProduct((b - origin).toVector2D(), along);
            if ((da < 0) != (db < 0)) ends[count++] = a + (b - a) * (da / (da - db));
        }
        if (count == 2)
            for (int j = 0; j <= 32; ++j) ring.append(ends[0] + (ends[1] - ends[0]) * (j / 32.f));
    }
    if (ring.isEmpty()) return false;
    const auto transverse = [&](const QVector3D &p) { return QVector2D::dotProduct((p - origin).toVector2D(), across); };
    const auto [left, right] = std::minmax_element(ring.cbegin(), ring.cend(), [&](const auto &a, const auto &b) {
        return transverse(a) < transverse(b);
    });
    const auto [back, palm] = std::minmax_element(ring.cbegin(), ring.cend(), [](const auto &a, const auto &b) { return a.z() < b.z(); });
    const float center = .5f * (transverse(*left) + transverse(*right)), depth = .5f * (back->z() + palm->z());
    double sideAngles[2]{};
    bool reachedVirtualSkin = false, translucentRim = false, opaquePalm = false;
    for (const auto &p : ring) {
        const double degrees = std::atan2(double(transverse(p) - center), double(p.z() - depth)) * (180. / 3.141592653589793);
        PressureSample full, patch;
        const bool hit = locatePressureSample(hand, region.finger, p, true, full) && full.opacity > 0;
        const bool local = locatePressureSample(hand, region.finger, p, false, patch) && patch.opacity > 0;
        if (hit != local || (std::abs(degrees) < 83 && !hit) || (std::abs(degrees) > 88 && hit)) {
            out << "Glove patch " << regionIndex << ", unexpected mask at " << degrees << " degrees, full/patch " << hit << '/' << local << Qt::endl;
            return false;
        }
        if (!hit) continue;
        translucentRim |= std::abs(degrees) > 77 && std::abs(degrees) < 84 && full.opacity > 0 && full.opacity < 245;
        opaquePalm |= std::abs(degrees) < 45 && full.opacity == 255;
        auto &maximum = sideAngles[degrees > 0];
        maximum = std::max(maximum, std::abs(degrees));
        reachedVirtualSkin |= std::abs(degrees) > 75 && full.distanceLoss > 0;
    }
    narrowest = std::min(narrowest, sideAngles[0] + sideAngles[1]);
    widest = std::max(widest, sideAngles[0] + sideAngles[1]);
    const bool ok = reachedVirtualSkin && translucentRim && opaquePalm && sideAngles[0] > 85 && sideAngles[1] > 85;
    if (!ok) out << "Glove patch " << regionIndex << ", side angles " << sideAngles[0] << ", " << sideAngles[1] << Qt::endl;
    return ok;
}

bool gloveCoversPalmarSurfaces(QTextStream &out)
{
    using namespace tactileGlove;
    bool ok = true;
    const auto validWeights = [](int region, const PointWeights &w) {
        float sum=0;
        for (int k=0;k<4;++k) {
            if (w.nodes[k]<0 || w.nodes[k]>=patchLayout(region).nativeCount || w.weights[k]<-.001f) return false;
            sum+=w.weights[k];
        }
        return std::abs(sum-1)<.001f;
    };
    for (const auto hand : {Hand::Left, Hand::Right}) {
        const auto &mesh = model(hand);
        const auto &nativeCoverage = fingerCoverage(hand);
        const auto &standardCoverage = fingerCoverage(hand, true);
        std::array<int, 2> totals{};
        double narrowest = 180, widest = 0;
        for (int f = 0; f < FingersPerHand; ++f) {
            QVector<int> regions;
            for (const auto &r : mesh.regions) {
                if (int(r.finger) != f) continue;
                regions.append(r.index);
                ok &= gloveHeatmapWrapsArray(hand,r.index,narrowest,widest,out);
            }
            ok &= standardCoverage[f].size() > nativeCoverage[f].size();
            for (bool interpolated : {false, true}) {
                const auto &coverage = interpolated ? standardCoverage[f] : nativeCoverage[f];
                int assigned = 0;
                for (int i = 1; i < regions.size(); ++i) {
                    const int lower=regions[i-1], upper=regions[i];
                    QVector<QVector2D> dots;
                    for (const auto &site : coverage) {
                        const auto &s=site.sample;
                        if (std::min(s.nearRegion,s.farRegion)!=lower || std::max(s.nearRegion,s.farRegion)!=upper) continue;
                        ok &= validWeights(s.nearRegion,s.nearPoints) && validWeights(s.farRegion,s.farPoints)
                            && s.distanceLoss>0 && site.surface.normal.z()>=.5f
                            && std::abs(site.surface.normal.lengthSquared()-1)<.0001f;
                        dots.append(site.surface.position.toVector2D());
                    }
                    const bool valid = gloveGapMatchesDisplayPitch(mesh.regions[lower],mesh.regions[upper],dots,interpolated);
                    out << "Glove gap " << int(hand) << '/' << lower << '-' << upper
                        << (interpolated ? ", standard points " : ", native points ") << dots.size()
                        << ", spacing and bounds " << valid << Qt::endl;
                    ok &= valid;
                    assigned += int(dots.size());
                }
                ok &= assigned == coverage.size() && assigned>0;
                totals[interpolated] += assigned;
            }
        }
        out << "Glove inter-patch display points " << int(hand) << ", native / standard: " << totals[0] << " / " << totals[1]
            << ", independent heat arcs " << narrowest << " to " << widest << " degrees" << Qt::endl;
    }
    return ok;
}

void checkGloveContactSpread(const std::function<void(const QString &, bool)> &check, QTextStream &out)
{
    using namespace tactileGlove;
    bool local = true, falloff = true, bounded = true, thumbEdge = true, bridgeMidpoints = true, dotsMatchHeat = true;
    bool nativeHeat = true, softHeat = true;
    for (const auto hand : {Hand::Left, Hand::Right}) {
        Readings readings{};
        const auto &mesh = model(hand);
        // Fill physically internal sites; no measured interior force can leak to the outside.
        for (int i=0; i<RegionsPerHand; ++i) {
            const auto &layout=patchLayout(i);
            if (layout.rows.size()>2)
                readings[arrayIndex(hand,i)][layout.referencePoint]={-2400,1800,2500};
        }
        for (const auto &finger : fingerCoverage(hand))
            for (const auto &dot : finger) local &= tactile::sameForce(dot.sample.force(hand,readings),{});
        // Uniform load may only decay outside the measured boundary. Opposite signs cancel in a gap.
        Readings loaded{};
        for (auto &array : loaded) array.fill({0,0,1800});
        bool foundThumb=false, foundGap=false;
        for (const auto &dot : fingerCoverage(hand)[int(Finger::Thumb)]) {
            const auto &s=dot.sample;
            const auto z=s.force(hand,loaded).z;
            thumbEdge &= z>=0 && z<1800;
            foundThumb=true;
        }
        for (const auto &dot : fingerCoverage(hand)[int(Finger::Index)]) {
            const auto &s=dot.sample;
            if (s.nearRegion==s.farRegion) continue;
            loaded[arrayIndex(hand,s.farRegion)].fill({0,0,-1800});
            bridgeMidpoints &= std::abs(s.force(hand,loaded).z)<=1800*(1-s.between)+.01;
            loaded[arrayIndex(hand,s.farRegion)].fill({0,0,1800});
            foundGap=true;
        }
        thumbEdge &= foundThumb;
        bridgeMidpoints &= foundGap;
        const int proximal = arrayIndex(hand, 2), middle = arrayIndex(hand, 3);
        const auto profile = [&](double lower, double upper, int column) {
            // Energise just one column; the centre measurements above must never feed the gap.
            readings[proximal][1].z = lower;
            readings[middle][5].z = upper;
            const auto a = mesh.regions[2].points[column-1].position;
            const auto b = mesh.regions[3].points[4+column-1].position;
            std::array<double, 51> z{};
            for (int i = 0; i <= 50; ++i) {
                PressureSample sample;
                if (!locatePressureSample(hand, Finger::Index, a + (b - a) * (i / 50.f), true, sample)) {
                    falloff = false;
                    continue;
                }
                z[i] = sample.force(hand, readings).z;
            }
            return z;
        };
        const auto light = profile(400, 400, 2);
        constexpr double firmLoad = 2400; // Reaches the midpoint across the two inset patch edges.
        const auto firm = profile(firmLoad, firmLoad, 2);
        const auto single = profile(2400, 100, 2);
        const auto reverse = profile(100, 2400, 2);
        const auto adjacent = profile(2400, 2400, 1);
        const auto saturated = profile(9000, 9000, 2);
        int lightReach = 0, firmReach = 0;
        for (int i = 1; i <= 25; ++i) {
            lightReach += light[i] > 1;
            firmReach += firm[i] > 1;
            falloff &= light[i] <= light[i - 1] + 1 && firm[i] <= firm[i - 1] + 1 && light[i] <= firm[i];
            bounded &= single[i] <= single[i - 1] + 1 && single[50 - i] < 100
                && reverse[i] < 100 && saturated[i] < tactileGlyphs::PressureColorMaximum;
        }
        falloff &= lightReach > 0 && lightReach < firmReach && light[25] == 0 && firm[25] > 0;
        bounded &= std::abs(firm[0] - firmLoad) < .1 && std::abs(firm[50] - firmLoad) < .1
            && single[25] == 0 && std::abs(saturated[0] - 9000) < 1;
        // The bridging columns curve slightly in XY between the two arrays.
        local &= *std::max_element(adjacent.cbegin(), adjacent.cend()) < 15;
        out << "Glove edge spread " << (hand == Hand::Left ? "left" : "right")
            << ", gap midpoint at 400 / " << firmLoad << " counts: " << light[25] << " / " << firm[25]
            << ", active samples in the first half: " << lightReach << " / " << firmReach << " of 25" << Qt::endl;

        // Every visible inter-patch dot shares the heat field's physical sample coordinates.
        for (int region = 0; region < RegionsPerHand; ++region)
            for (int i = 0; i < patchLayout(region).nativeCount; ++i)
                readings[arrayIndex(hand, region)][i] = {-2000., 900., 700. + 200. * (i % 5) + 100. * (i / 5)};
        HandNormalReadings z;
        for (int i = 0; i < int(z.size()); ++i)
            z[i] = float(readings[arrayIndex(hand, i / WireSlots)][i % WireSlots].z);
        int compared = 0;
        double maxDifference = 0;
        QVector3D worst;
        int worstFinger = -1;
        for (int finger = 0; finger < FingersPerHand; ++finger) {
            for (const auto &dot : fingerCoverage(hand)[finger]) {
                PressureSample heat;
                if (!locatePressureSample(hand, Finger(finger), dot.surface.position, true, heat)) continue;
                const auto a = dot.sample.force(hand, readings), b = heat.force(hand, readings);
                const auto error = std::max({std::abs(a.z - b.z), std::abs(a.x - b.x), std::abs(a.y - b.y),
                                             double(std::abs(dot.sample.heatValue(z) - heat.heatValue(z)))});
                if (error > maxDifference) { maxDifference = error; worst = dot.surface.position; worstFinger = finger; }
                ++compared;
            }
        }
        int validDotCount=0;
        for (const auto &digit : fingerCoverage(hand)) validDotCount+=digit.size();
        dotsMatchHeat &= compared==validDotCount && compared>0 && maxDifference<5;
        out << "Glove virtual dot/heat comparisons " << compared << ", max difference " << maxDifference
            << " counts at finger " << worstFinger << " XYZ " << worst.x() << ", " << worst.y() << ", " << worst.z() << Qt::endl;
        for (bool whole : {false, true}) {
            for (int region = 0; region < RegionsPerHand; ++region) {
                const auto &patch = mesh.regions[region];
                for (int i = 0; i < patchLayout(region).nativeCount; ++i) {
                    PressureSample sample;
                    const bool hit=locatePressureSample(hand,patch.finger,patch.points[i].position,whole,sample);
                    const auto expected=z[region*WireSlots+i];
                    if (!hit || std::abs(sample.heatValue(z)-expected)>=.25f) {
                        out<<"Heat node "<<int(hand)<<'/'<<region<<'/'<<i<<" hit "<<hit<<" actual "<<sample.heatValue(z)<<" expected "<<expected<<Qt::endl;
                        nativeHeat=false;
                    }
                }
            }
            // A weak loaded edge previously became transparent within a quarter of a native pitch.
            HandNormalReadings lightTip{};
            constexpr int indexTip = 4;
            std::fill_n(lightTip.begin() + indexTip * WireSlots, patchLayout(indexTip).nativeCount, 188.f);
            const auto &p = mesh.regions[indexTip].footprint;
            const auto heatAt = [&](float pitches) {
                PressureSample sample;
                const auto position = p[21].position + pitches * (p[21].position - p[16].position);
                return locatePressureSample(hand, Finger::Index, position, whole, sample) ? sample.heatValue(lightTip) : 0.f;
            };
            const float edge = heatAt(0), shoulder = heatAt(.25f), tail = heatAt(1), end = heatAt(2);
            softHeat &= std::abs(edge - 188.f) < .1f && shoulder > .75f * edge && shoulder < edge
                && tail > SimulatedNormalBias + SimulatedNormalRipple && tail < shoulder
                && end > 0 && end < SimulatedNormalBias + SimulatedNormalRipple && heatAt(3.1f) == 0;
        }
    }
    check("GLOVE_ONLY_LOCAL_MEASURED_EDGE_TAXELS_FEED_VIRTUAL_COVERAGE", local);
    check("GLOVE_STRONGER_CONTACT_EXTENDS_FARTHER_AND_WEAK_CONTACT_REACHES_ZERO", falloff);
    check("GLOVE_WEAK_SIDE_BOUNDS_SPREAD_FROM_A_STRONG_OPPOSING_EDGE", bounded);
    check("GLOVE_THUMB_VIRTUAL_POINTS_ATTENUATE_MEASURED_EDGE", thumbEdge);
    check("GLOVE_OPPOSING_SIGN_GAP_STAYS_BOUNDED", bridgeMidpoints);
    check("GLOVE_VIRTUAL_DOTS_AND_HEATMAP_SHARE_MEASUREMENT_COORDINATES", dotsMatchHeat);
    check("GLOVE_HEATMAP_REPRODUCES_EACH_NATIVE_FZ_IN_BOTH_COVERAGE_MODES", nativeHeat);
    check("GLOVE_LIGHT_EDGE_HEAT_EXTENDS_AND_FADES_IN_BOTH_COVERAGE_MODES", softHeat);
}

bool gloveInterpolatesMeasuredGaps()
{
    using namespace tactileGlove;
    ArrayReadings proximal{}, middle{};
    proximal.fill({32, -24, 16});
    middle.fill({-16, 24, 80});
    for (const auto hand : {Hand::Left, Hand::Right}) {
        const auto &regions = model(hand).regions;
        // The two index phalanx patches have parallel rows, so their projected distance gives the gap fraction.
        const auto &lower = regions[2], &upper = regions[3];
        const auto along = (lower.points[0].position - lower.points[4].position).toVector2D().normalized();
        const auto start = lower.points[0].position.toVector2D();
        const float span = QVector2D::dotProduct(upper.points[4].position.toVector2D() - start, along);
        for (bool dense : {false, true}) {
            int count = 0;
            for (const auto &dot : fingerCoverage(hand, dense)[int(Finger::Index)]) {
                const auto &s = dot.sample;
                if (std::min(s.nearRegion, s.farRegion) != 2) continue;
                const bool nearLower = s.nearRegion == 2;
                const auto &nearEdge = nearLower ? proximal : middle;
                const auto &farEdge = nearLower ? middle : proximal;
                const auto force = dot.measuredForce(nearEdge, &farEdge);
                const double t = QVector2D::dotProduct(dot.surface.position.toVector2D() - start, along) / span;
                const double w = t * t * (3 - 2*t);
                const auto single = dot.measuredForce(nearEdge, nullptr);
                const auto alongColumns = (lower.points[3].position - lower.points[0].position).toVector2D();
                if (std::abs(force.x - (32 - 48*w)) > .02 || std::abs(force.y - (-24 + 48*w)) > .02 ||
                    std::abs(force.z - (16 + 64*w)) > .02 || std::abs(single.x) > std::abs(nearEdge[0].x) ||
                    (std::abs(t - .5) < .1 && std::abs(single.x) > .2 * std::abs(nearEdge[0].x)) ||
                    QVector2D::dotProduct(dot.tangents.x.toVector2D(), alongColumns) <= 0 ||
                    QVector2D::dotProduct(dot.tangents.y.toVector2D(), along) <= 0 ||
                    std::abs(QVector3D::dotProduct(dot.surface.normal, dot.tangents.x)) > .001f) return false;
                ++count;
            }
            if (!count) return false;
        }
    }
    return true;
}

bool gloveDrawsMeasuredGapArrows(const QString &path)
{
    using namespace tactileGlove;
    TactileGloveCanvas view;
    view.resize(760, 740);
    view.setHands(DisplayHands::Left);
    view.frontView();
    TactileGloveCanvas::Options options;
    options.measuredCounts = options.fullFingerCoverage = true;
    options.resultantArrows = false;
    options.gain = 75;
    options.arrowWidth = 2.1;
    Readings readings{};
    readings[arrayIndex(Hand::Left, 2)].fill({30, 12, 0});
    readings[arrayIndex(Hand::Left, 3)].fill({130, 80, 0});
    readings[arrayIndex(Hand::Left, 4)].fill({-75, 30, 0});
    view.setOptions(options);
    view.setReadings(readings, {}, 0);
    view.grab();
    const auto &glove = model(Hand::Left);
    const TactileProjection wide(view.size(), {}, view.cameraDistance(), 0, 0);
    clickGlove(view, wide.project(glove.regions[3].footprint[12].position).toPointF(), true);
    settle(600);
    const auto &bounds = glove.fingerBounds[int(Finger::Index)];
    const TactileProjection close(view.size(), .5f * (bounds.minimum + bounds.maximum), view.cameraDistance(), 0, 0);
    const auto middle = .25f * (glove.regions[2].points[1].position + glove.regions[2].points[2].position +
                                glove.regions[3].points[5].position + glove.regions[3].points[6].position);
    for (bool dense : {false, true}) {
        options.interpolated = dense;
        options.pointArrows = options.componentArrows = false;
        view.setOptions(options);
        const auto dots = view.grab().toImage();
        const auto &gap = fingerCoverage(Hand::Left, dense)[int(Finger::Index)];
        const auto nearest = std::min_element(gap.cbegin(), gap.cend(), [&](const CoveragePoint &a, const CoveragePoint &b) {
            return (a.surface.position - middle).lengthSquared() < (b.surface.position - middle).lengthSquared();
        });
        if (nearest == gap.cend()) return false;
        const auto site = close.project(nearest->surface.position + .45f * nearest->surface.normal).toPointF();
        const auto pixel = (site * dots.devicePixelRatio()).toPoint();
        const QRect sample(pixel - QPoint(10, 10), QSize(21, 21));
        const auto idle = dots.copy(sample);
        for (bool components : {false, true}) {
            options.pointArrows = !components;
            options.componentArrows = components;
            view.setOptions(options);
            const auto image = view.grab().toImage();
            if (image.copy(sample) == idle) return false;
            if (dense && components && !image.save(path + ".glove-measured-gap-xyz.png")) return false;
        }
        view.setReadings({}, {}, 0);
        if (view.grab().toImage().copy(sample) != idle) return false;
        view.setReadings(readings, {}, 0);
    }
    return true;
}

bool gloveThumbPadsVisibleOnReset(QTextStream &out)
{
    using namespace tactileGlove;
    TactileGloveCanvas view;
    view.resize(980, 860);
    TactileGloveCanvas::Options options;
    options.mode = DisplayMode::NormalShear;
    options.opacity = 1;
    options.interpolated = options.fullFingerCoverage = true;
    for (auto hand : {Hand::Left, Hand::Right}) {
        view.setHands(hand == Hand::Left ? DisplayHands::Left : DisplayHands::Right);
        view.resetView();
        options.spatialReadings = false;
        view.setOptions(options);
        const auto housing = view.grab().toImage();
        options.spatialReadings = true;
        view.setOptions(options);
        const auto dots = view.grab().toImage();
        const TactileProjection camera(view.size(), {}, view.cameraDistance(), -9, 0);
        const auto visible = [&](const SensorPoint &site) {
            const auto p = camera.project(site.position + .45f * site.normal);
            const auto pixel = (p.toPointF() * dots.devicePixelRatio()).toPoint();
            if (!dots.rect().contains(pixel) || dots.pixel(pixel) == housing.pixel(pixel)) return false;
            // Leave enough palm surface around each glyph to distinguish it from the silhouette.
            const int radius = qCeil(camera.pixels(1.5, p.z()) * dots.devicePixelRatio());
            for (int y = -radius; y <= radius; ++y) {
                for (int x = -radius; x <= radius; ++x) {
                    if (x*x + y*y > radius*radius) continue;
                    const auto near = pixel + QPoint(x, y);
                    if (!housing.rect().contains(near) || housing.pixel(near) == tactileGlyphs::Background.rgb()) return false;
                }
            }
            return true;
        };
        for (const auto &region : model(hand).regions) {
            if (region.finger != Finger::Thumb) continue;
            if (!std::all_of(region.footprint.begin(), region.footprint.end(),
                [](const SensorPoint &p) { return std::isfinite(p.position.z()); })) return false;
            const auto count = std::count_if(region.points.cbegin(), region.points.cend(), visible);
            out << "Thumb reset view " << int(hand) << '/' << region.index << ", visible with clearance "
                << count << '/' << region.points.size() << Qt::endl;
            if (count != region.points.size()) return false;
        }
    }
    return true;
}

bool captureGlovePads(const QString &path)
{
    using namespace tactileGlove;
    TactileGloveCanvas view;
    view.resize(980, 860);
    TactileGloveCanvas::Options options;
    options.fullFingerCoverage = true;
    options.shearArrows = true;
    for (const auto hand : {DisplayHands::Left, DisplayHands::Right}) {
        view.setHands(hand);
        view.frontView();
        const auto center = view.rect().center();
        QWheelEvent zoom(center, view.mapToGlobal(center), {}, QPoint(0, 240), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(&view, &zoom);
        dragGlove(&view, {0, 70}, Qt::MiddleButton);
        const auto prefix = path + (hand == DisplayHands::Left ? ".left-" : ".right-");
        options.mode = DisplayMode::NormalShear;
        options.interpolated = false;
        view.setOptions(options);
        if (!view.grab().save(prefix + "native.png")) return false;
        options.interpolated = true;
        view.setOptions(options);
        if (!view.grab().save(prefix + "standard.png")) return false;
        options.mode = DisplayMode::NormalHeatmapShear;
        view.setOptions(options);
        if (!view.grab().save(prefix + "heatmap.png")) return false;
        if (hand == DisplayHands::Left) {
            Simulation grip;
            grip.setPreset(Preset::Grip, 0);
            grip.tick(800'000'000, 5000);
            view.setReadings(grip.displayed(), {}, 150);
            if (!view.grab().save(prefix + "grip-heatmap.png")) return false;
            options.mode = DisplayMode::NormalShear;
            view.setOptions(options);
            if (!view.grab().save(prefix + "grip-points.png")) return false;
            view.setReadings({}, {}, 0);
        }
    }
    return true;
}

bool gloveAddsPointsOnlyOnFront(const QString &path, QTextStream &out, bool lowCost)
{
    using namespace tactileGlove;
    auto *rendering = RenderingSettings::instance();
    const bool previous = rendering->lowCostRendering();
    const auto restore = qScopeGuard([&] { rendering->setLowCostRendering(previous); });
    rendering->setLowCostRendering(lowCost);
    TactileGloveCanvas view;
    view.resize(800, 640);
    Simulation simulation;
    simulation.setPreset(Preset::Grip, 0);
    simulation.tick(500'000'000, 5000);
    view.setReadings(simulation.displayed(), simulation.baseline(), 0);
    TactileGloveCanvas::Options options;
    options.componentArrows = options.resultantArrows = false;
    bool ok = true;
    for (const bool dense : {false, true}) {
        options.interpolated = dense;
        for (const bool dots : {false, true}) {
            options.mode = dots ? DisplayMode::DotMatrix : DisplayMode::Xyz;
            options.opacity = dots ? 0 : 1; // Also test orientation with the housing hidden.
            options.fullFingerCoverage = false;
            view.setOptions(options);
            view.frontView();
            const auto arrays = view.grab().toImage();
            options.fullFingerCoverage = true;
            view.setOptions(options);
            const auto front = view.grab().toImage();
            dragGlove(&view, {400, 0}); // Half a turn from the palm to the back.
            const auto back = view.grab().toImage();
            options.fullFingerCoverage = false;
            view.setOptions(options);
            const auto backArrays = view.grab().toImage();
            const bool frontChanged = front != arrays, backMatches = back == backArrays;
            out << "Palmar views " << (lowCost ? "low cost " : "standard ") << (dense ? "standard" : "native") << (dots ? " dots" : " XYZ")
                << ": front gained points " << frontChanged << ", back identical " << backMatches << Qt::endl;
            ok &= frontChanged && backMatches;
            if (lowCost && !dots) {
                const auto prefix = path + (dense ? ".glove-palmar-standard" : ".glove-palmar-25");
                ok &= front.save(prefix + "-front.png") && back.save(prefix + "-back.png");
            }
        }
    }
    return ok;
}

bool measureGloveRefresh(QTimer *timer, QWidget *scene, QWidget *curve, int density, QTextStream &out)
{
    class PaintCount final : public QObject {
    public:
        int paints = 0;
        bool eventFilter(QObject *, QEvent *event) override {
            if (event->type() == QEvent::Paint) ++paints;
            return false;
        }
    } sceneCount, curveCount;
    if (!timer || !timer->isActive()) return false;
    scene->installEventFilter(&sceneCount);
    curve->installEventFilter(&curveCount);
    QEventLoop run;
    int frames = 0;
    QObject::connect(timer, &QTimer::timeout, &run, [&] { ++frames; });
    QElapsedTimer elapsed;
    elapsed.start();
    // Fill the ten-second history in the first pass; measure the denser view with a full chart.
    QTimer::singleShot(density == 8 ? 11000 : 3000, Qt::PreciseTimer, &run, &QEventLoop::quit);
    run.exec();
    const double seconds = elapsed.nsecsElapsed() * 1e-9;
    const auto *glove = qobject_cast<TactileGloveCanvas *>(scene);
    out << "Glove live, both hands, full coverage, "
        << (glove && glove->options().mode == tactileGlove::DisplayMode::NormalHeatmapShear ? "heatmap, " : "")
        << density << " points in selected array, viewport "
        << scene->width() << 'x' << scene->height() << ": " << frames / seconds << " samples/s, "
        << sceneCount.paints / seconds << " scene paints/s, " << curveCount.paints / seconds << " curve paints/s" << Qt::endl;
    return timer->interval() == 20 && timer->timerType() == Qt::PreciseTimer && frames > 0
        && frames <= seconds * tactileGlove::MaximumSimulationHz + 2
        && sceneCount.paints >= .85 * frames && curveCount.paints >= .85 * frames;
}

bool gloveBaseHasContinuousShading(const QImage &image, const TactileProjection &projection,
                                   const tactileGlove::Region &proximal, QVector3D handOffset)
{
    auto along = proximal.footprint[22].position - proximal.footprint[2].position;
    along.setZ(0);
    along.normalize();
    const QVector3D across(along.y(), -along.x(), 0);
    // Cross the palm-to-finger transition below the first sensor row. A hard
    // triangle boundary produces an abrupt step even when its edge is antialiased.
    for (float lateral : {-3.f, 0.f, 3.f}) {
        const auto start = handOffset + proximal.footprint[12].position + lateral * across;
        int low = 255, high = 0, previous = -1;
        for (int step = 0; step <= 46; ++step) {
            const auto p = projection.project(start + (-18.f + .25f * step) * along).toPointF();
            const auto pixel = (p * image.devicePixelRatio()).toPoint();
            if (!image.rect().contains(pixel)) return false;
            const int green = qGreen(image.pixel(pixel));
            if (previous >= 0 && std::abs(green - previous) > 10) return false;
            low = std::min(low, green);
            high = std::max(high, green);
            previous = green;
        }
        if (high - low < 12) return false;
    }
    return true;
}

bool gloveFocusesEachFinger(const QString &path, QTextStream &out)
{
    using namespace tactileGlove;
    TactileGloveCanvas view;
    view.resize(740, 720);
    TactileGloveCanvas::Options options;
    options.interpolated = true;
    options.resultantArrows = options.componentArrows = false;
    view.setOptions(options);
    Simulation simulation;
    simulation.setPreset(Preset::Grip, 0);
    simulation.tick(670'000'000, 5000);
    const auto &readings = simulation.displayed();
    view.setReadings(readings, {}, 0);
    int pickedArray = -1, pickedPoint = -1;
    QObject::connect(&view, &TactileGloveCanvas::pointSelected, &view, [&](int array, int point) {
        pickedArray = array;
        pickedPoint = point;
    });
    for (const auto hand : {Hand::Left, Hand::Right}) {
        const auto &glove = model(hand);
        const auto other = hand == Hand::Right ? Hand::Left : Hand::Right;
        const QVector3D offset((model(other).boundsSize.x() + 24) * (hand == Hand::Right ? .5f : -.5f), 0, 0);
        for (int i = 0; i < RegionsPerHand; ++i) {
            const auto &region = glove.regions[i];
            if (region.segment != Segment::Proximal) continue;
            view.frontView();
            const auto before = view.grab().toImage();
            const double overview = view.cameraDistance();
            const TactileProjection wide(view.size(), {}, overview, 0, 0);
            const auto gap = (region.footprint[12].position + glove.regions[i + 1].footprint[12].position) * .5f;
            clickGlove(view, wide.project(gap + offset).toPointF(), true);
            const auto failed = [&](const char *stage) {
                out << "Finger " << int(hand) << '/' << int(region.finger) << ' ' << stage
                    << ", overview " << overview << ", current " << view.cameraDistance() << Qt::endl;
                return false;
            };
            if (std::abs(view.cameraDistance() - overview) > .01) return failed("jumped on entry");
            settle(180);
            const double midway = view.cameraDistance();
            settle(390);
            if (!(view.cameraDistance() < midway && midway < overview)) return failed("did not zoom through intermediate distance");
            if (hand == Hand::Left && region.finger == Finger::Ring) {
                auto grid = options;
                grid.mode = DisplayMode::NormalShear;
                grid.fullFingerCoverage = true;
                view.setReadings({}, {}, 0);
                for (const bool dense : {false, true}) {
                    grid.interpolated = dense;
                    view.setOptions(grid);
                    if (!view.grab().save(path + (dense ? ".glove-grid-focus-standard.png" : ".glove-grid-focus-25.png")))
                        return failed("coverage screenshot");
                }
                view.setOptions(options);
                view.setReadings(readings, {}, 0);
            }
            const auto image = view.grab().toImage();
            const auto &bounds = glove.fingerBounds[int(region.finger)];
            const auto target = (bounds.minimum + bounds.maximum) * .5f + offset;
            const TactileProjection close(view.size(), target, view.cameraDistance(), 0, 0);
            const auto location = [&](const SensorPoint &point) {
                return close.project(point.position + point.normal * .45f + offset).toPointF();
            };
            const auto point = location(region.points[patchLayout(i).nativeCount]);
            pickedArray = pickedPoint = -1;
            clickGlove(view, point);
            if (pickedArray != arrayIndex(hand, i) || pickedPoint != patchLayout(i).nativeCount) {
                out << "Focused point mismatch " << int(hand) << '/' << i << " picked " << pickedArray << '/' << pickedPoint << Qt::endl;
                return false;
            }
            if (hand == Hand::Right && region.finger == Finger::Middle) {
                const auto peer = location(glove.regions[3].points[3]);
                const auto pixel = [&](QPointF p) { return image.pixelColor((p * image.devicePixelRatio()).toPoint()); };
                const auto selected = pixel(point), faded = pixel(peer);
                if (!image.save(path + ".glove-finger-focus.png")) return failed("capture failed");
                Readings flat{};
                for (auto &array : flat) array.fill({0, 0, 1500});
                view.setReadings(flat, {}, 0);
                const auto uniform = view.grab().toImage();
                if (!gloveBaseHasContinuousShading(uniform, close, region, offset)
                    || !uniform.save(path + ".glove-finger-base.png")) return failed("abrupt palm-to-finger shading");
                view.setReadings(readings, {}, 0);
                const auto selectedColor = tactileGlyphs::forceColor(samplePoint(i,readings[arrayIndex(hand, i)],patchLayout(i).nativeCount).z);
                const auto peerColor = tactileGlyphs::forceColor(readings[arrayIndex(hand, 3)][3].z);
                if (selected.rgb() != selectedColor.rgb() || faded == tactileGlyphs::Background
                    || faded.green() >= peerColor.green() - 20) {
                    out << "Digit colour " << selected.name() << " peer " << faded.name() << Qt::endl;
                    return failed("unexpected foreground or context");
                }
                const auto focusedDistance = view.cameraDistance();
                pickedArray = pickedPoint = -1;
                clickGlove(view, peer);
                settle(150);
                if (view.cameraDistance() <= focusedDistance) return failed("outside click waited to restore");
                sendGloveMouse(view, QEvent::MouseButtonDblClick, peer);
                sendGloveMouse(view, QEvent::MouseButtonRelease, peer);
                if (pickedArray != arrayIndex(hand, 3) || pickedPoint != 3)
                    return failed("double-click lost the original region during the camera transition");
                settle(550);
                const auto &indexBounds = glove.fingerBounds[int(Finger::Index)];
                const TactileProjection retargeted(view.size(), (indexBounds.minimum + indexBounds.maximum) * .5f + offset,
                                                   view.cameraDistance(), 0, 0);
                const auto &indexPoint = glove.regions[3].points[3];
                view.grab(); // Refresh picking geometry after the camera settles.
                clickGlove(view, retargeted.project(indexPoint.position + indexPoint.normal * .45f + offset).toPointF());
                if (pickedArray != arrayIndex(hand, 3) || pickedPoint != 3) return failed("retarget mismatch");
            }
            // A neighbouring fingertip can enter a viewport corner when the thumb is enlarged.
            const auto current = view.grab().toImage();
            QPointF background(-1, -1);
            for (int y = 2; y < current.height() && background.x() < 0; y += 19)
                for (int x = 2; x < current.width(); x += 19)
                    if (current.pixelColor(x, y) == tactileGlyphs::Background) {
                        background = QPointF(x, y) / current.devicePixelRatio();
                        break;
                    }
            if (background.x() < 0) return failed("no empty background in frame");
            clickGlove(view, background);
            settle(570);
            if (std::abs(view.cameraDistance() - overview) > .01 || view.grab().toImage() != before) return failed("did not restore original view");
        }
    }
    return true;
}

bool gloveRestoresManualView()
{
    using namespace tactileGlove;
    TactileGloveCanvas view;
    view.resize(720, 720);
    view.setHands(DisplayHands::Right);
    view.frontView();
    view.grab();
    dragGlove(&view, {-40, 16});
    dragGlove(&view, {18, -12}, Qt::MiddleButton);
    const auto orbit = QQuaternion::fromEulerAngles(-7.2f, 18.f, 0);
    const float scale = float(2 * view.cameraDistance() * TactileProjection::HalfFovTangent / view.height());
    const auto target = orbit.rotatedVector(QVector3D(-18, -12, 0) * scale);
    const auto center = view.rect().center();
    QWheelEvent wheel(center, view.mapToGlobal(center), {}, {0, 120}, Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
    QApplication::sendEvent(&view, &wheel);
    const double distance = view.cameraDistance();
    const auto before = view.grab().toImage();
    const auto &glove = model(Hand::Right);
    const TactileProjection wide(view.size(), target, distance, -7.2, 18.);
    const auto tip = wide.project(glove.regions[7].footprint[12].position).toPointF();
    clickGlove(view, tip, true);
    settle(550);
    if (view.cameraDistance() >= distance) return false;
    const auto &bounds = glove.fingerBounds[int(Finger::Middle)];
    const TactileProjection close(view.size(), (bounds.minimum + bounds.maximum) * .5f, view.cameraDistance(), 0, 0);
    const auto palm = close.project(glove.regions[5].footprint[12].position - QVector3D(4, 21, 0)).toPointF();
    const auto focused = view.grab().toImage();
    if (!view.rect().contains(palm.toPoint()) || focused.pixelColor((palm * focused.devicePixelRatio()).toPoint()) == tactileGlyphs::Background)
        return false;
    clickGlove(view, palm);
    settle(200);
    const double returning = view.cameraDistance();
    settle(380);
    if (returning >= distance || distance != view.cameraDistance() || view.grab().toImage() != before) return false;
    clickGlove(view, tip, true);
    settle(130);
    view.setHands(DisplayHands::Left);
    const auto left = view.grab().toImage();
    settle(550);
    return view.grab().toImage() == left;
}

void measureGloveRendering(QTextStream &out, bool interpolated)
{
    using namespace tactileGlove;
    TactileGloveCanvas view;
    view.resize(720, 720);
    view.frontView();
    TactileGloveCanvas::Options options;
    options.interpolated = interpolated;
    view.setOptions(options);
    Simulation simulation;
    simulation.setPreset(Preset::Grip, 0);
    QImage image(view.size() * view.devicePixelRatioF(), QImage::Format_RGB32);
    image.setDevicePixelRatio(view.devicePixelRatioF());
    for (const bool orbit : {false, true}) {
        QVector<double> timings;
        for (int frame = 0; frame < 37; ++frame) {
            simulation.tick(frame * 33'000'000LL, 5000);
            QElapsedTimer timer;
            timer.start();
            if (orbit) dragGlove(&view, {frame % 2 ? 12 : -12, 0});
            view.setReadings(simulation.displayed(), simulation.baseline(), 150);
            view.render(&image);
            if (frame >= 5) timings.append(timer.nsecsElapsed() * 1e-6);
        }
        std::sort(timings.begin(), timings.end());
        out << "Glove render " << (orbit ? "orbit" : "fixed") << ", " << (interpolated ? "standard" : "native")
            << " points per array, " << image.width() << 'x' << image.height()
            << " physical pixels, median " << timings[timings.size() / 2] << " ms" << Qt::endl;
    }
    if (!interpolated || !qEnvironmentVariableIsSet("CXWL_GLOVE_TEST_DIR")) return;
    options.mode = DisplayMode::NormalHeatmapShear;
    options.fullFingerCoverage = true;
    view.setOptions(options);
    view.frontView();
    for (int changed : {0, 1, ArrayCount}) {
        QVector<double> timings;
        Readings values{};
        for (auto &region : values)
            for (auto &point : region) point.z = 700;
        for (int frame = 0; frame < 37; ++frame) {
            for (int r = 0; r < changed; ++r)
                for (auto &point : values[r]) point.z = 700 + 30 * frame;
            QElapsedTimer timer;
            timer.start();
            view.setReadings(values, {}, 0);
            view.render(&image);
            if (frame >= 5) timings.append(timer.nsecsElapsed() * 1e-6);
        }
        std::sort(timings.begin(), timings.end());
        out << "Glove heatmap fixed, changed regions " << changed << "/" << ArrayCount << ", "
            << image.width() << 'x' << image.height() << " physical pixels, median "
            << timings[timings.size() / 2] << " ms" << Qt::endl;
    }
}

bool hasSolidColor(const QImage &image, const QColor &color)
{
    const auto rgb = image.convertToFormat(QImage::Format_RGB32);
    for (int y = 0; y < rgb.height(); ++y) {
        const auto *row = reinterpret_cast<const QRgb *>(rgb.constScanLine(y));
        if (std::find(row, row + rgb.width(), color.rgb()) != row + rgb.width()) return true;
    }
    return false;
}

bool gloveCardShowsHand(QAbstractButton *card, tactileGlove::DisplayHands hands)
{
    // Sample only the icon, clear of the card border and caption.
    const auto icon = card->grab(QRect(6, 10, card->width() - 12, 66)).toImage().convertToFormat(QImage::Format_RGB32);
    const auto accent = card->palette().color(QPalette::Active, QPalette::Highlight);
    const double middle = icon.width() * .5;
    int upperLeft = 0, upperRight = 0, centerInk = 0;
    for (int y = 0; y < icon.height(); ++y) {
        const auto *row = reinterpret_cast<const QRgb *>(icon.constScanLine(y));
        for (int x = 0; x < icon.width(); ++x) {
            const auto rgb = row[x];
            if (std::max({std::abs(qRed(rgb) - accent.red()), std::abs(qGreen(rgb) - accent.green()),
                          std::abs(qBlue(rgb) - accent.blue())}) > 60) continue;
            if (std::abs(x + .5 - middle) < 1.5 * icon.devicePixelRatio()) ++centerInk;
            if (y < .46 * icon.height()) {
                if (x < middle) ++upperLeft; else ++upperRight;
            }
        }
    }
    // The four upright fingers sit opposite the thumb. The two palms have an empty gap between them.
    using tactileGlove::DisplayHands;
    if (hands == DisplayHands::Both) return !centerInk && upperLeft > 0 && upperRight > 0;
    return centerInk && (hands == DisplayHands::Left ? upperLeft > 1.3 * upperRight : upperRight > 1.3 * upperLeft);
}

// In normal/shear mode only the arrows use light, low-saturation ink. Count connected
// marks in the rendered view so the check also covers occlusion, head size and density.
QVector<QRect> gloveShearMarks(const QImage &rendered)
{
    auto image = rendered.convertToFormat(QImage::Format_RGB32);
    const auto ink = [](QRgb rgb) {
        const int r = qRed(rgb), g = qGreen(rgb), b = qBlue(rgb);
        return r > 110 && g > 120 && b > 136 && std::max({r, g, b}) - std::min({r, g, b}) < 55;
    };
    QVector<QRect> marks;
    QVector<QPoint> pending;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            if (!ink(image.pixel(x, y))) continue;
            const QPoint seed(x, y);
            QRect bounds(seed, seed);
            pending.append(seed);
            image.setPixel(seed, qRgb(0, 0, 0));
            while (!pending.isEmpty()) {
                const auto p = pending.takeLast();
                bounds |= QRect(p, p);
                for (int j = -1; j <= 1; ++j) for (int i = -1; i <= 1; ++i) {
                    const QPoint neighbor = p + QPoint(i, j);
                    if (image.valid(neighbor) && ink(image.pixel(neighbor))) {
                        image.setPixel(neighbor, qRgb(0, 0, 0));
                        pending.append(neighbor);
                    }
                }
            }
            marks.append(bounds);
        }
    }
    return marks;
}

void checkGloveShearMode(const std::function<void(const QString &, bool)> &check, const QString &path, QTextStream &out)
{
    using namespace tactileGlove;
    TactileGloveCanvas view;
    view.resize(940, 850);
    TactileGloveCanvas::Options options;
    options.mode = DisplayMode::NormalShear;
    options.shearArrows = true;
    options.componentArrows = options.resultantArrows = false;
    view.setOptions(options);
    view.frontView();
    Readings load{};
    for (auto &array : load) array.fill({0, 520, 1100});
    view.setReadings(load, {}, 0);
    const auto marks = [&] { return gloveShearMarks(view.grab().toImage()); };
    const auto checkEachMode = [&](const QString &pose) {
        const QColor arrowColor(237, 244, 248);
        const ShearOverlay quiet{};
        for (auto mode : {DisplayMode::Xyz, DisplayMode::DotMatrix, DisplayMode::NormalShear, DisplayMode::NormalHeatmapShear}) {
            auto settings = options;
            settings.mode = mode;
            settings.shearArrows = false;
            view.setOptions(settings);
            const auto off = view.grab().toImage();
            settings.shearArrows = true;
            view.setOptions(settings);
            check(QStringLiteral("GLOVE_SHEAR_%1_MODE_%2_ON_AND_OFF").arg(pose).arg(int(mode)),
                  !hasSolidColor(off, arrowColor) && hasSolidColor(view.grab().toImage(), arrowColor));
            view.setReadings(load, {}, 0, nullptr, nullptr, &quiet);
            check(QStringLiteral("GLOVE_STABLE_SHEAR_%1_MODE_%2_PRESERVES_OTHER_LAYERS").arg(pose).arg(int(mode)),
                  view.grab().toImage() == off);
            view.setReadings(load, {}, 0);
        }
        view.setOptions(options);
    };
    const auto pair = marks().size();
    view.setHands(DisplayHands::Right);
    view.frontView();
    const auto single = marks().size();
    options.interpolated = options.fullFingerCoverage = true;
    view.setOptions(options);
    check("GLOVE_SHEAR_OVERVIEW_ONE_ARROW_PER_NATIVE_ARRAY", pair == ArrayCount && single == RegionsPerHand && marks().size() == single);
    checkEachMode(QStringLiteral("OVERVIEW"));

    const auto &glove = model(Hand::Right);
    const int array = arrayIndex(Hand::Right, 6);
    const auto &region = glove.regions[6];
    const TactileProjection wide(view.size(), {}, view.cameraDistance(), 0, 0);
    Readings isolated{};
    const auto impulse = [&](double x, double z) {
        isolated[array][patchLayout(6).referencePoint] = {x, 0, z};
        view.setReadings(isolated, {}, 0);
        return view.grab().toImage();
    };
    const auto push = impulse(8500, 1100);
    const auto forward = gloveShearMarks(push);
    const auto reverse = gloveShearMarks(impulse(-8500, 1100));
    const auto shorter = gloveShearMarks(impulse(4250, 1100));
    const auto harder = impulse(8500, 2100);
    const auto normal = impulse(0, 2100);
    check("GLOVE_SHEAR_DIRECTION_LENGTH_AND_INDEPENDENT_NORMAL_COLOR", forward.size() == 1 && reverse.size() == 1
          && shorter.size() == 1 && forward.front().left() > reverse.front().right()
          && forward.front().width() > shorter.front().width() && gloveShearMarks(harder) == forward
          && gloveShearMarks(normal).isEmpty() && hasSolidColor(push, tactileGlyphs::forceColor(1100))
          && hasSolidColor(harder, tactileGlyphs::forceColor(2100)));

    Simulation simulation;
    simulation.setPreset(Preset::Grip, 0);
    simulation.tick(800'000'000, 5000);
    view.setReadings(simulation.displayed(), {}, 150);
    const bool overviewSaved = view.grab().save(path + ".glove-shear-overview.png");
    clickGlove(view, wide.project(region.footprint[12].position).toPointF(), true);
    view.setReadings(load, {}, 0);
    check("GLOVE_SHEAR_HIDDEN_DURING_FOCUS", marks().isEmpty());
    settle(600);
    const auto dense = marks().size();
    options.interpolated = options.fullFingerCoverage = false;
    view.setOptions(options);
    const auto native = marks().size();
    out << "Visible shear arrows, both / right / focused middle native / focused middle standard + coverage: "
        << pair << " / " << single << " / " << native << " / " << dense << Qt::endl;
    check("GLOVE_SHEAR_FOCUS_ONLY_34_NATIVE_ARROWS", native == 34 && dense == native);
    checkEachMode(QStringLiteral("FOCUSED"));
    options.interpolated = options.fullFingerCoverage = true;
    view.setOptions(options);
    view.setReadings(simulation.displayed(), {}, 150);
    check("GLOVE_SHEAR_SIMULATION_SCREENSHOTS", overviewSaved && view.grab().save(path + ".glove-shear-focused.png"));
    clickGlove(view, {2, 2});
    settle(600);
    view.setReadings(load, {}, 0);
    check("GLOVE_SHEAR_RESTORE_RETURNS_TO_ARRAY_ARROWS", marks().size() == RegionsPerHand);
}

bool gloveShearChoicesMatch(TactileGloveWidget &widget, const std::array<bool, 4> &choices)
{
    using tactileGlove::DisplayMode;
    auto *mode = widget.findChild<QComboBox *>("gloveDisplayMode");
    const auto *toggle = widget.findChild<QPushButton *>("gloveShearResultant");
    const auto *canvas = widget.findChild<TactileGloveCanvas *>();
    const auto *width = widget.findChild<QDoubleSpinBox *>("gloveArrowWidthGain");
    const auto *size = widget.findChild<QDoubleSpinBox *>("gloveResultantSizeGain");
    if (!mode || mode->count() != int(choices.size()) || !toggle || !canvas || !width || !size) return false;
    for (int i = 0; i < mode->count(); ++i) {
        mode->setCurrentIndex(i);
        const bool hasArrows = i == int(DisplayMode::Xyz) || choices[i];
        if (!toggle->isEnabled() || toggle->isChecked() != choices[i] || canvas->options().shearArrows != choices[i]
            || width->isEnabled() != hasArrows || size->isEnabled() != hasArrows) return false;
    }
    return true;
}

void checkPalmSurfaces(const std::function<void(const QString &, bool)> &check)
{
    using namespace tactileGlove;
    bool numbered = true, isolated = true, cleared = true;
    for (const auto hand : {Hand::Left, Hand::Right}) {
        const auto &glove = model(hand);
        TactileGloveCanvas view;
        view.resize(800, 760);
        view.setHands(hand == Hand::Left ? DisplayHands::Left : DisplayHands::Right);
        view.frontView();
        TactileGloveCanvas::Options options;
        options.mode = DisplayMode::NormalHeatmapShear;
        options.measuredCounts = options.fullFingerCoverage = true;
        view.setOptions(options);
        const TactileProjection front(view.size(), {}, view.cameraDistance(), 0, 0);
        const auto atCenter = [&](const QImage &image, int region) {
            const auto &p = glove.regions[region].points[10].position;
            return image.pixelColor((front.project(p).toPointF() * image.devicePixelRatio()).toPoint());
        };
        std::array<quint64, ArrayCount> times{};
        view.setReadings({}, {}, 0, &times);
        const auto bare = view.grab().toImage();
        for (int r : {ThumbPalm, LittlePalm}) {
            const auto &points = glove.regions[r].points;
            const int other = r == ThumbPalm ? LittlePalm : ThumbPalm;
            const float mirror = hand == Hand::Right ? 1.f : -1.f;
            const float direction = r == ThumbPalm ? 1.f : -1.f;
            // In the labelled photo A3 starts by the wrist, E3 by the fingers.
            numbered &= direction * (points[18].position.y() - points[0].position.y()) > 0
                && direction * mirror * (points[0].position.x() - points[2].position.x()) > 0;
            for (int i = 0; i < PalmPoints; ++i) {
                const auto &uv = patchLayout(r).sites[i].uv;
                numbered &= std::abs(uv.x() * 2 - i % 3) < .001f && std::abs((1 - uv.y()) * 6 - i / 3) < .001f;
            }
            const auto index = arrayIndex(hand, r);
            Readings load{};
            load[index].fill({0, 0, 2200});
            times[index] = 1;
            view.setReadings(load, {}, 0, &times);
            const auto image = view.grab().toImage();
            isolated &= atCenter(image, r).saturation() > 100 && atCenter(image, other) == atCenter(bare, other);
            times[index] = 0;
            view.setReadings(load, {}, 0, &times);
            cleared &= view.grab().toImage() == bare;
        }
    }
    check("GLOVE_PALMS_OPPOSITE_P1_ENDS_AND_MIRRORED_3_BY_7_NUMBERING", numbered);
    check("GLOVE_PALMS_HEAT_STAYS_ON_LOADED_PAD_BOTH_HANDS", isolated);
    check("GLOVE_PALMS_STALE_LOAD_CLEARS_BOTH_HANDS", cleared);
}

void checkGlovePressureSurface(const std::function<void(const QString &, bool)> &check, const QString &path)
{
    using namespace tactileGlove;
    TactileGloveCanvas view;
    view.resize(800, 760);
    view.setHands(DisplayHands::Right);
    view.frontView();
    TactileGloveCanvas::Options options;
    options.shearArrows = true;
    const auto &glove = model(Hand::Right);
    const auto &index = glove.regions[2];
    const auto &next = glove.regions[3];
    const TactileProjection front(view.size(), {}, view.cameraDistance(), 0, 0);
    const auto colorAt = [&](const QImage &image, const QVector3D &p) {
        return image.pixelColor((front.project(p).toPointF() * image.devicePixelRatio()).toPoint());
    };
    const auto nearPressure = [](const QColor &color, double counts) {
        return color.saturation() > 100 && std::abs(color.hue() - tactileGlyphs::forceColor(counts).hue()) <= 10;
    };
    const auto render = [&](DisplayMode mode) {
        options.mode = mode;
        view.setOptions(options);
        return view.grab().toImage();
    };
    const auto bare = render(DisplayMode::NormalHeatmapShear);
    const auto quietDots = render(DisplayMode::NormalShear);
    Readings readings{};
    for (auto &array : readings) array.fill({0, 0, 2000});
    view.setReadings(readings, {}, 0);
    const auto loadedDots = view.grab().toImage();
    // Where the two dot colors agree the point renderer shows only housing, axes or background.
    bool originalHousing = true;
    for (int y = 0; y < bare.height(); ++y)
        for (int x = 0; x < bare.width(); ++x)
            if (quietDots.pixel(x, y) == loadedDots.pixel(x, y)) originalHousing &= bare.pixel(x, y) == quietDots.pixel(x, y);
    Simulation idle;
    idle.setPreset(Preset::Rest, 0);
    idle.tick(800'000'000, 5000);
    options.fullFingerCoverage = true;
    view.setReadings(idle.displayed(), {}, 150);
    check("GLOVE_HEATMAP_REST_PRESET_IS_THE_ORIGINAL_UNCOLORED_HOUSING", options.modelColorAtRest && originalHousing
          && loadedDots != quietDots && bare != quietDots && render(DisplayMode::NormalHeatmapShear) == bare);
    options.modelColorAtRest = false;
    view.setReadings({}, {}, 0);
    const auto blue = render(DisplayMode::NormalHeatmapShear);
    check("GLOVE_ZERO_PRESSURE_BLUE_CAN_BE_RESTORED", blue != bare && nearPressure(colorAt(blue, index.footprint[12].position), 0));
    options.modelColorAtRest = true;
    options.fullFingerCoverage = false;
    for (int a=0; a<ArrayCount; ++a)
        for (int i=0; i<patchLayout(a%RegionsPerHand).nativeCount; ++i) readings[a][i].z = 2400*patchLayout(a%RegionsPerHand).sites[i].uv.x();
    view.setReadings(readings, {}, 0);
    const auto dots = render(DisplayMode::NormalShear);
    const auto patches = render(DisplayMode::NormalHeatmapShear);
    const auto left = .5f * (index.footprint[5].position + index.footprint[11].position);
    const auto right = .5f * (index.footprint[8].position + index.footprint[14].position);
    const auto gap = .5f * (index.footprint[22].position + next.footprint[2].position);
    check("GLOVE_HEATMAP_INTERPOLATES_FZ_ACROSS_THE_ARRAY_SURFACE",
          nearPressure(colorAt(patches, left), 300) && nearPressure(colorAt(patches, right), 2100)
          && !nearPressure(colorAt(dots, left), 300) && !nearPressure(colorAt(patches, gap), 1200));
    options.fullFingerCoverage = true;
    readings[arrayIndex(Hand::Right, 3)] = {};
    view.setReadings(readings, {}, 0);
    const auto whole = render(DisplayMode::NormalHeatmapShear);
    options.interpolated = true;
    const auto measuredEdge = .5f * (index.points[1].position + index.points[2].position);
    const auto nearEdge = measuredEdge + .2f * (next.footprint[2].position - index.footprint[22].position);
    const auto edgeColor = colorAt(whole, measuredEdge), fadingColor = colorAt(whole, nearEdge);
    check("GLOVE_HEATMAP_FADES_FROM_THE_MEASURED_EDGE_TO_AN_UNLOADED_GAP_AT_BOTH_DENSITIES",
          nearPressure(edgeColor, 1200) && fadingColor.saturation() > 100 && fadingColor.hue() > edgeColor.hue() + 10
          && fadingColor.hue() < tactileGlyphs::forceColor(0).hue() && colorAt(whole, gap) == colorAt(bare, gap)
          && whole == render(DisplayMode::NormalHeatmapShear));
    view.setReadings(readings, readings, 0);
    const auto tared = view.grab().toImage();
    check("GLOVE_HEATMAP_USES_TARED_NORMAL_READINGS", tared == bare);

    const auto loadPatch = [&](int region, double pressure) {
        Readings contact{};
        contact[arrayIndex(Hand::Right, region)].fill({0, 0, pressure});
        view.setReadings(contact, {}, 0);
        return view.grab().toImage();
    };
    const auto weak = loadPatch(2, 65), stronger = loadPatch(2, 125), moved = loadPatch(3, 700);
    const auto center = index.footprint[12].position;
    const auto channelChange = [&](const QImage &image) {
        const auto a = colorAt(bare, center), b = colorAt(image, center);
        return std::max({std::abs(a.red() - b.red()), std::abs(a.green() - b.green()), std::abs(a.blue() - b.blue())});
    };
    check("GLOVE_HEATMAP_LIGHT_TOUCH_FADES_IN_AND_RELEASE_CLEARS_ONLY_THE_OLD_PATCH",
          channelChange(weak) > 0 && channelChange(weak) < channelChange(stronger) && channelChange(moved) == 0
          && nearPressure(colorAt(moved, next.footprint[12].position), 700));
    options.heatmapGain = 4.f;
    view.setOptions(options);
    const bool weakVisible = channelChange(loadPatch(2, 65)) > channelChange(weak);
    options.heatmapGain = 100.f;
    view.setOptions(options);
    const auto highGainStops = view.heatmapScaleStops();
    check("GLOVE_HEATMAP_HIGH_SENSITIVITY_REVEALS_LIGHT_CONTACT_AND_PRESERVES_SIMULATED_IDLE",
          weakVisible && loadPatch(2, SimulatedNormalBias + SimulatedNormalRipple) == bare &&
          nearPressure(colorAt(loadPatch(2, 65), center), tactileGlyphs::PressureColorMaximum) &&
          !highGainStops.isEmpty() && highGainStops.back().first <= 1. &&
          std::is_sorted(highGainStops.begin(), highGainStops.end(), [](const auto &a, const auto &b) { return a.first < b.first; }));
    options.measuredCounts = true;
    options.heatmapGain = 4.f;
    view.setOptions(options);
    const auto quarterLoad = loadPatch(2, 125);
    const bool saturated = nearPressure(colorAt(loadPatch(2, 900), center), tactileGlyphs::PressureColorMaximum);
    options.heatmapGain = 1.f;
    view.setOptions(options);
    check("GLOVE_HEATMAP_MEASURED_GAIN_SCALES_COLOR_AND_OPACITY_AND_CLAMPS_AT_FULL_SCALE",
          saturated && quarterLoad == loadPatch(2, 500));
    options.measuredCounts = false;

    // Follow a light patch from the middle array into the unpressed proximal gap.
    options.fullFingerCoverage = false;
    view.setReadings({}, {}, 0);
    const auto quietPatch = render(DisplayMode::NormalHeatmapShear);
    readings = {};
    readings[arrayIndex(Hand::Right, 3)].fill({0, 0, 188});
    view.setReadings(readings, {}, 0);
    const auto loadedPatch = view.grab().toImage();
    const auto contrast = [&](float rows) {
        const auto edge = .5f * (next.points[5].position + next.points[6].position);
        const auto p = edge + rows * (next.footprint[7].position - next.footprint[2].position);
        const auto a = colorAt(quietPatch, p), b = colorAt(loadedPatch, p);
        return std::max({std::abs(a.red() - b.red()), std::abs(a.green() - b.green()), std::abs(a.blue() - b.blue())});
    };
    const int core = contrast(1.8f);
    QSet<int> intermediate;
    for (int i = 1; i < 72; ++i) {
        const int alphaSignal = contrast(-i / 24.f);
        if (alphaSignal > 4 && alphaSignal < .95 * core) intermediate.insert(alphaSignal);
    }
    check("GLOVE_HEAT_RIM_FADES_OUTSIDE_THE_MEASURED_PATCH",
          core > 30 && std::abs(contrast(0) - core) < 20 && contrast(-.5f) > contrast(-1.f)
          && contrast(-.5f) > 0 && contrast(-3.f) == 0 && intermediate.size() >= 3);
    options.fullFingerCoverage = true;
    for (auto &array : readings) array.fill({0, 520, 1100});
    view.setReadings(readings, {}, 0);
    const auto sameArrows = [&](int expected) {
        const auto points = render(DisplayMode::NormalShear);
        const auto heat = render(DisplayMode::NormalHeatmapShear);
        const QRgb white = qRgb(237, 244, 248);
        int corePixels = 0;
        for (int y = 0; y < points.height(); ++y) {
            for (int x = 0; x < points.width(); ++x) {
                const QRgb a = points.pixel(x, y), b = heat.pixel(x, y);
                if (a != white && b != white) continue;
                ++corePixels;
                if (std::max({std::abs(qRed(a) - qRed(b)), std::abs(qGreen(a) - qGreen(b)), std::abs(qBlue(a) - qBlue(b))}) > 3)
                    return false;
            }
        }
        return corePixels > expected && gloveShearMarks(points).size() == expected;
    };
    check("GLOVE_HEATMAP_USES_THE_SAME_15_OVERVIEW_ARROWS", sameArrows(RegionsPerHand));
    Simulation sim;
    sim.setPreset(Preset::Pinch, 0);
    sim.tick(800'000'000, 5000);
    view.setReadings(sim.displayed(), {}, 150);
    options.fullFingerCoverage = false;
    const bool savedPatches = render(DisplayMode::NormalHeatmapShear).save(path + ".glove-heatmap-arrays.png");
    options.fullFingerCoverage = true;
    const bool savedHand = render(DisplayMode::NormalHeatmapShear).save(path + ".glove-heatmap-hand.png");
    clickGlove(view, front.project(index.footprint[12].position).toPointF(), true);
    const auto moving = view.grab().toImage();
    view.setReadings({}, {}, 0);
    check("GLOVE_HEATMAP_HIDES_THE_FORCE_LAYER_DURING_FOCUS", moving == view.grab().toImage());
    options.measuredCounts = true;
    const auto unloaded = render(DisplayMode::NormalHeatmapShear);
    view.setReadings(readings, {}, 0);
    check("GLOVE_MEASURED_FULL_COVERAGE_STAYS_VISIBLE_DURING_FOCUS", unloaded != view.grab().toImage());
    options.measuredCounts = false;
    view.setOptions(options);
    settle(600);
    view.setReadings(readings, {}, 0);
    check("GLOVE_HEATMAP_USES_THE_SAME_34_FOCUSED_INDEX_ARROWS", sameArrows(34));
    view.setReadings(sim.displayed(), {}, 150);
    const bool savedDots = render(DisplayMode::NormalShear).save(path + ".glove-index-points.png");
    check("GLOVE_HEATMAP_COMPARISON_SCREENSHOTS", savedPatches && savedHand && savedDots
          && render(DisplayMode::NormalHeatmapShear).save(path + ".glove-index-heatmap.png"));
    const auto edgeContact = [&](double counts, const QString &suffix) {
        Readings contact{};
        for (int i=0; i<patchLayout(3).nativeCount; ++i) {
            const auto uv=patchLayout(3).sites[i].uv;
            const double across=4*uv.x()-2, along=4*(uv.y()-1);
            contact[arrayIndex(Hand::Right, 3)][i].z = counts * std::exp(-.4 * across * across - .2 * along * along);
        }
        view.setReadings(contact, {}, 0);
        return view.grab().save(path + suffix);
    };
    check("GLOVE_LIGHT_AND_FIRM_CONTACT_AT_THE_SAME_ARRAY_EDGE",
          edgeContact(400, ".glove-contact-light.png") && edgeContact(2200, ".glove-contact-firm.png"));
    Readings sideLoad{};
    for (int r : {2, 3, 4}) sideLoad[arrayIndex(Hand::Right, r)].fill({0, 0, 2500});
    view.setReadings(sideLoad, {}, 0);
    dragGlove(&view, {167, 0});
    const auto leftSide = view.grab().toImage();
    dragGlove(&view, {-334, 0});
    const auto rightSide = view.grab().toImage();
    check("GLOVE_HEAT_AT_BOTH_75_DEGREE_SIDE_VIEWS", leftSide != rightSide
          && leftSide.save(path + ".glove-heat-side-left.png") && rightSide.save(path + ".glove-heat-side-right.png"));
    view.frontView();
    dragGlove(&view, {400, 0});
    options.opacity = 0;
    view.setReadings({}, {}, 0);
    const auto back = render(DisplayMode::NormalHeatmapShear);
    view.setReadings(readings, {}, 0);
    const auto backLoaded = view.grab().toImage();
    if (back != backLoaded) {
        back.save(path + ".glove-heatmap-back-rest.png");
        backLoaded.save(path + ".glove-heatmap-back-loaded.png");
    }
    check("GLOVE_HEATMAP_AND_SHEAR_REMAIN_PALMAR_WITH_HIDDEN_HOUSING", back == backLoaded);

    view.setHands(DisplayHands::Left);
    view.frontView();
    options.opacity = .29;
    options.fullFingerCoverage = options.interpolated = true;
    options.shearArrows = false;
    Readings tips{};
    const auto &leftHand = model(Hand::Left);
    for (const auto &patch : leftHand.regions)
        if (patch.segment == Segment::Tip) tips[arrayIndex(Hand::Left, patch.index)].fill({0, 0, 1600});
    view.setReadings(tips, {}, 0);
    const auto loadedTips = render(DisplayMode::NormalHeatmapShear);
    const TactileProjection leftFront(view.size(), {}, view.cameraDistance(), 0, 0);
    bool continuous = true;
    for (const auto &patch : leftHand.regions) {
        if (patch.segment != Segment::Tip) continue;
        for (int step = 1; step < 10; ++step) {
            const float t = step / 10.f;
            const auto p = (1-t) * patch.points[0].position + t * patch.points[1].position;
            const auto pixel = (leftFront.project(p).toPointF() * loadedTips.devicePixelRatio()).toPoint();
            continuous &= nearPressure(loadedTips.pixelColor(pixel), 1600);
        }
    }
    check("GLOVE_HEATMAP_RENDERED_ACROSS_ALL_FIVE_DISTAL_PAIRS", continuous);
    Simulation contact;
    contact.setPreset(Preset::FingertipContact, 0);
    contact.tick(750'000'000, 5000);
    view.setReadings(contact.displayed(), {}, 0);
    options.shearArrows = true;
    check("GLOVE_STANDARD_FINGERTIP_CONTACT_SCREENSHOT",
          render(DisplayMode::NormalHeatmapShear).save(path + ".glove-fingertip-contact.png"));

    options.fullFingerCoverage = options.shearArrows = options.interpolated = false;
    const auto &indexMiddle = leftHand.regions[3];
    clickGlove(view, leftFront.project(indexMiddle.footprint[12].position).toPointF(), true);
    settle(600);
    for (auto &region : tips) region.fill({0, 0, 1500});
    view.setReadings(tips, {}, 0);
    const bool nativeSaved = render(DisplayMode::NormalShear).save(path + ".glove-index-physical.png");
    options.interpolated = true;
    check("GLOVE_PHYSICAL_AND_STANDARD_INDEX_SAME_POSE", nativeSaved &&
          render(DisplayMode::NormalShear).save(path + ".glove-index-standard.png"));
    view.frontView();
    options.fullFingerCoverage = true;
    const double overviewDistance = view.cameraDistance();
    const bool coveredHand = render(DisplayMode::NormalShear).save(path + ".glove-gap-coverage.png");
    clickGlove(view, leftFront.project(leftHand.regions[1].footprint[12].position).toPointF(), true);
    settle(600);
    check("GLOVE_WHOLE_HAND_AND_FOCUSED_THUMB_STANDARD_COVERAGE",
          coveredHand && view.cameraDistance() < overviewDistance &&
          view.grab().save(path + ".glove-thumb-coverage.png"));
}

void checkGloveTransitionOverlays(const std::function<void(const QString &, bool)> &check, const QString &path)
{
    using namespace tactileGlove;
    TactileGloveCanvas view;
    view.resize(620, 640);
    view.setHands(DisplayHands::Right);
    view.frontView();
    TactileGloveCanvas::Options options;
    options.interpolated = options.pointArrows = true;
    view.setOptions(options);
    Readings loaded{};
    for (auto &array : loaded) array.fill({1700, -1300, 2000});
    const auto loadedColor = tactileGlyphs::forceColor(2000);
    const auto sensorsHidden = [&] {
        // Both grabs happen in one event-loop turn, at exactly the same camera pose.
        view.setReadings({}, {}, 0);
        const auto unloadedImage = view.grab().toImage();
        view.setReadings(loaded, {}, 0);
        const auto loadedImage = view.grab().toImage();
        return loadedImage == unloadedImage && !hasSolidColor(loadedImage, loadedColor)
            && !hasSolidColor(unloadedImage, tactileGlyphs::forceColor(0));
    };
    // The joint is in the gap between physical arrays. Use its housing colour as the camera-alignment reference.
    const auto before = view.grab().toImage();
    options.fullFingerCoverage = true;
    view.setOptions(options);
    const auto &glove = model(Hand::Right);
    const TactileProjection wide(view.size(), {}, view.cameraDistance(), 0, 0);
    const auto joint = wide.project((glove.regions[5].footprint[12].position + glove.regions[6].footprint[12].position) * .5f).toPointF();
    const auto wrist = wide.project({0, -.43f * glove.boundsSize.y(), 0}).toPointF();
    clickGlove(view, joint, true);
    const auto first = view.grab().toImage();
    const auto sameSurface = [&](QPointF logical) {
        const auto pixel = (logical * before.devicePixelRatio()).toPoint();
        const auto expected = before.pixelColor(pixel);
        return expected != tactileGlyphs::Background && std::abs(first.pixelColor(pixel).green() - expected.green()) <= 6;
    };
    check("GLOVE_ANIMATION_PREVIEW_ALIGNS_PALM_AND_FINGER_WITH_VIEWPORT", sameSurface(wrist) && sameSurface(joint));
    const bool hiddenAtStart = sensorsHidden();
    settle(170);
    check("GLOVE_FOCUS_HIDES_ORIGINAL_INTERPOLATED_POINTS_AND_FORCE_ARROWS", hiddenAtStart && sensorsHidden());
    view.grab().save(path + ".glove-focusing.png");
    settle(500);
    const auto focused = view.grab().toImage();
    check("GLOVE_FOCUS_END_SHOWS_LATEST_READINGS", hasSolidColor(before, tactileGlyphs::forceColor(0))
          && hasSolidColor(focused, loadedColor));
    focused.save(path + ".glove-focused.png");

    const auto &bounds = glove.fingerBounds[int(Finger::Middle)];
    const TactileProjection close(view.size(), (bounds.minimum + bounds.maximum) * .5f, view.cameraDistance(), 0, 0);
    const auto peer = close.project(glove.regions[3].points[3].position).toPointF();
    clickGlove(view, peer, true);
    settle(150);
    check("GLOVE_RETARGET_HIDES_SENSOR_OVERLAYS", sensorsHidden());
    settle(500);
    check("GLOVE_RETARGET_END_SHOWS_SENSOR_OVERLAYS", hasSolidColor(view.grab().toImage(), loadedColor));

    options.mode = DisplayMode::DotMatrix;
    options.interpolated = false;
    view.setOptions(options);
    clickGlove(view, {2, 2});
    settle(160);
    check("GLOVE_RETURN_HIDES_DOT_MATRIX", sensorsHidden());
    settle(500);
    check("GLOVE_RETURN_END_SHOWS_DOT_MATRIX", hasSolidColor(view.grab().toImage(), loadedColor));
    const auto wheel = [&] {
        const auto center = view.rect().center();
        QWheelEvent event(center, view.mapToGlobal(center), {}, {0, 120}, Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        const double distance = view.cameraDistance();
        QApplication::sendEvent(&view, &event);
        return view.cameraDistance() < distance && hasSolidColor(view.grab().toImage(), loadedColor);
    };
    check("GLOVE_MANUAL_WHEEL_KEEPS_SENSORS_VISIBLE", wheel());
    const TactileProjection zoomed(view.size(), {}, view.cameraDistance(), 0, 0);
    clickGlove(view, zoomed.project(glove.regions[7].footprint[12].position).toPointF(), true);
    settle(100);
    check("GLOVE_WHEEL_INTERRUPT_IMMEDIATELY_RESTORES_SENSORS", sensorsHidden() && wheel());
}

bool gloveUsesMagneticGlyphStyle(const QString &path)
{
    using namespace tactileGlove;
    constexpr int regionIndex = 6;
    constexpr int inspectedPoint = 7;
    TactileGloveCanvas view;
    view.resize(700, 760);
    view.setHands(DisplayHands::Right);
    dragGlove(&view, {-76, 38});
    TactileSceneAdapter magnetic;
    magnetic.setPalette(view.palette());
    Readings readings{};
    const int array = arrayIndex(Hand::Right, regionIndex);
    readings[array][0] = {9000, 0, 0};
    readings[array][3] = {0, 9000, 0};
    readings[array][inspectedPoint] = {0, 0, 9000};
    view.setReadings(readings, {}, 0);

    TactileGloveCanvas::Options options;
    options.gain = 10;
    options.arrowWidth = 6;
    options.componentArrows = options.resultantArrows = false;
    view.setOptions(options);
    const auto dots = view.grab().toImage();
    view.setSelection(array, inspectedPoint, QStringLiteral("Right hand · Middle finger · Middle"));
    const bool plainDots = dots == view.grab().toImage() && hasSolidColor(dots, magnetic.forceColor(9000));

    options.pointArrows = true;
    view.setOptions(options);
    const auto point = view.grab().toImage();
    options.pointArrows = false;
    options.componentArrows = true;
    view.setOptions(options);
    const auto components = view.grab().toImage();
    const QRect arrowArea(0, 0, components.width(), components.height() / 2);
    options.componentArrows = false;
    options.resultantArrows = true;
    view.setOptions(options);
    const auto resultant = view.grab().toImage();
    options.shearArrows = true;
    view.setOptions(options);
    const auto combined = view.grab().toImage();
    const bool bothResultants = hasSolidColor(combined, magnetic.accent()) && hasSolidColor(combined, QColor(237, 244, 248));
    options.shearArrows = false;
    options.pointArrows = options.componentArrows = true;
    options.gain = 10;
    options.arrowWidth = 1.5;
    view.setOptions(options);
    const bool captured = view.grab().save(path + ".glove-force-glyphs.png");

    view.frontView();
    const auto beforeClick = view.grab().toImage();
    const auto &contact = model(Hand::Right).regions[regionIndex].points[inspectedPoint];
    const TactileProjection projection(view.size(), {}, view.cameraDistance(), 0, 0);
    const auto click = projection.project(contact.position).toPointF();
    bool selected = false;
    QObject::connect(&view, &TactileGloveCanvas::pointSelected, &view, [&](int clickedArray, int clickedPoint) {
        selected = clickedArray == array && clickedPoint == inspectedPoint;
    });
    const auto global = view.mapToGlobal(click.toPoint());
    QMouseEvent press(QEvent::MouseButtonPress, click, global, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QMouseEvent release(QEvent::MouseButtonRelease, click, global, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(&view, &press);
    QApplication::sendEvent(&view, &release);
    const auto inspected = view.grab().toImage();
    const QRect upper(0, 0, inspected.width(), inspected.height() / 2);
    const bool inspectionOnly = selected && inspected != beforeClick && inspected.copy(upper) == beforeClick.copy(upper);
    return plainDots && inspectionOnly && bothResultants && hasSolidColor(point, magnetic.textColor()) && hasSolidColor(resultant, magnetic.accent())
        && std::all_of(std::begin(tactileGlyphs::AxisColors), std::end(tactileGlyphs::AxisColors),
                       [&](const QColor &axis) { return hasSolidColor(components.copy(arrowArea), axis); }) && captured;
}

bool gloveResultantsStartAtPatchCenters()
{
    using namespace tactileGlove;
    TactileGloveCanvas view;
    view.resize(1000, 960);
    TactileGloveCanvas::Options options;
    options.measuredCounts = true;
    options.componentArrows = false;
    options.arrowWidth = 3;
    const auto render = [&](const Readings &readings) {
        view.setReadings(readings, {}, 0);
        return view.grab().toImage();
    };
    for (const auto hand : {Hand::Left, Hand::Right}) {
        view.setHands(hand == Hand::Left ? DisplayHands::Left : DisplayHands::Right);
        view.frontView();
        Readings forward{}, backward{};
        for (const auto &region : model(hand).regions) {
            const auto array = arrayIndex(hand, region.index);
            const auto point = patchLayout(region.index).referencePoint;
            forward[array][point].x = 9000;
            backward[array][point].x = -9000;
        }
        for (bool dense : {false, true}) {
            options.interpolated = dense;
            view.setOptions(options);
            const auto idle = render({}), positive = render(forward), negative = render(backward);
            const TactileProjection projection(view.size(), {}, view.cameraDistance(), 0, 0);
            for (const auto &region : model(hand).regions) {
                const auto &center = region.footprint[FootprintNodes / 2];
                const auto screen = projection.project(center.position + center.normal * .45f).toPointF();
                const auto pixel = (screen * idle.devicePixelRatio()).toPoint();
                const QRect tail(pixel - QPoint(1, 1), QSize(3, 3));
                // Reversing the arrow leaves only its tail common to both directions.
                const auto baseline = idle.copy(tail);
                if (positive.copy(tail) == baseline || negative.copy(tail) == baseline) return false;
            }
        }
    }
    return true;
}

bool gloveUsesMagneticArrowScale()
{
    using namespace tactileGlove;
    constexpr int region=6, point=2;
    constexpr double force = 9000;
    TactileGloveCanvas view;
    view.resize(700, 760);
    view.setHands(DisplayHands::Right);
    view.frontView();
    Readings readings{};
    readings[arrayIndex(Hand::Right, region)][point].x = force;
    view.setReadings(readings, {}, 0);
    TactileGloveCanvas::Options options;
    options.componentArrows = options.resultantArrows = false;
    options.arrowWidth = 3;
    view.setOptions(options);
    const auto dots = view.grab().toImage();
    const auto &contact = model(Hand::Right).regions[region].points[point];
    const auto axis = QVector3D::crossProduct({0, 1, 0}, contact.normal).normalized();
    const auto anchor = contact.position + contact.normal * .45f;
    const TactileProjection projection(view.size(), {}, view.cameraDistance(), 0, 0);
    options.componentArrows = true;
    for (double gain : {1., 3., 25.}) {
        options.gain = gain;
        view.setOptions(options);
        const auto image = view.grab().toImage();
        int edge = -1;
        for (int y = 0; y < image.height(); ++y) {
            for (int x = image.width() - 1; x > edge; --x) {
                if (dots.pixel(x, y) == image.pixel(x, y)) continue;
                edge = x;
                break;
            }
        }
        const double length = TactileSceneAdapter::componentArrow(force, 0, gain)["length"].toDouble();
        const auto tip = projection.project(anchor + axis * float((length + 3) * tactileGlyphs::MillimetresPerUnit));
        if (edge < 0 || std::abs(edge - tip.x() * image.devicePixelRatio()) > 2 * image.devicePixelRatio()) return false;
    }
    return true;
}

float firstGloveSurfaceAt(const tactileGlove::Model &glove, float x, float z)
{
    float y = std::numeric_limits<float>::infinity();
    for (qsizetype i = 0; i < glove.indices.size(); i += 3) {
        const auto &a = glove.vertices[glove.indices[i]];
        const auto ab = glove.vertices[glove.indices[i + 1]] - a;
        const auto ac = glove.vertices[glove.indices[i + 2]] - a;
        const float area = ab.x() * ac.z() - ab.z() * ac.x();
        if (std::abs(area) < 1e-6f) continue;
        const float dx = x - a.x(), dz = z - a.z();
        const float u = (dx * ac.z() - dz * ac.x()) / area;
        const float v = (ab.x() * dz - ab.z() * dx) / area;
        if (std::min({u, v, 1 - u - v}) >= -1e-5f) y = std::min(y, a.y() + u * ab.y() + v * ac.y());
    }
    return y;
}

bool gloveHasBlindCuffPocket(const tactileGlove::Model &glove)
{
    if (!glove.valid) return false;
    const float cuffY = -.5f * glove.boundsSize.y();
    const float inf = std::numeric_limits<float>::infinity();
    float left = inf, right = -inf, front = inf, back = -inf;
    for (const auto &p : glove.vertices) {
        if (std::abs(p.y() - cuffY) > .01f) continue;
        left = std::min(left, p.x());
        right = std::max(right, p.x());
        front = std::min(front, p.z());
        back = std::max(back, p.z());
    }
    if (right - left < 43 || back - front < 13) return false;
    const float x = (left + right) * .5f, z = (front + back) * .5f;
    const float depth = firstGloveSurfaceAt(glove, x, z) - cuffY;
    return std::abs(depth - 52) < .1f
        && std::abs(firstGloveSurfaceAt(glove, x - 20, z) - cuffY) < .1f
        && std::abs(firstGloveSurfaceAt(glove, x + 20, z) - cuffY) < .1f
        && std::abs(firstGloveSurfaceAt(glove, x, z - 6) - cuffY) < .1f
        && std::abs(firstGloveSurfaceAt(glove, x, z + 6) - cuffY) < .1f;
}

void orbitUnderGlove(TactileGloveCanvas *scene)
{
    scene->frontView();
    dragGlove(scene, {0, -188});
}
}

int runPortSmokeTests(SensorMainWindow &window,LanguageManager &language,const QString &path)
{
    QFile file(path);if(!file.open(QIODevice::WriteOnly|QIODevice::Text))return 3;
    QTextStream out(&file);bool pass=true;
    const auto check=[&](const QString &name,bool ok){out<<name<<' '<<(ok?"PASS":"FAIL")<<Qt::endl;pass&=ok;};
    {
        auto *action = window.findChild<QAction *>("measurementCaptureAction");
        if (action)
            action->trigger();
        auto *page = window.findChild<MeasurementCaptureDialog *>("measurementCaptureDialog");
        auto *source = page ? page->findChild<QComboBox *>("measurementSource") : nullptr;
        auto *duration = page ? page->findChild<QSpinBox *>("measurementDuration") : nullptr;
        if (AppEdition::measurementCaptureEnabled()) {
            check("MEASUREMENT_PAGE_HAS_TWO_SOURCES_AND_DURATION_RANGE",
                source && source->count() == 2 && source->findData("rv1103") >= 0 && source->findData("gemini335") >= 0
                && duration && duration->minimum() == 30 && duration->maximum() == 60 && duration->value() == 30);
        } else {
            check("MEASUREMENT_PAGE_ABSENT", !action && !page);
        }
        if (page)
            page->hide();
        QTemporaryDir output(QFileInfo(path).absolutePath() + "/measurement-test-XXXXXX");
        if (output.isValid()) {
            DepthMeasurement::Job job;
            qint64 sequence = 0;
            const auto record = DepthMeasurement::record({output.path(), "fixture", "flat", 30, 750.0}, job, [&] {
                ++sequence;
                return DepthMeasurement::Frame{QByteArray::fromHex("f4010000"), {{"encoding", "y16_le"}}, {},
                    sequence, sequence * 1'000'000'000, DepthMeasurement::nowNs()};
            });
            QFile manifest(QDir(record.directory).filePath("session.json"));
            const auto data = manifest.open(QIODevice::ReadOnly)
                ? QJsonDocument::fromJson(manifest.readAll()).object() : QJsonObject();
            check("MEASUREMENT_WRITES_COMPLETE_INDEX_AND_PAYLOAD",
                record.status == "complete" && record.frames == 31 && record.spanNs == 30'000'000'000
                && data["status"] == "complete" && data["reference_distance_mm"] == 750.0
                && QFileInfo(QDir(record.directory).filePath("depth.bin")).size() == 124);

            DepthMeasurement::Job canceled;
            int calls = 0;
            const auto partial = DepthMeasurement::record({output.path(), "fixture", {}, 60, 0}, canceled, [&] {
                ++calls;
                if (calls == 2)
                    canceled.stop();
                return DepthMeasurement::Frame{QByteArray::fromHex("f401"), {{"encoding", "y16_le"}}, {},
                    calls, qint64(calls) * 1'000'000'000, DepthMeasurement::nowNs()};
            });
            check("MEASUREMENT_STOP_FINALIZES_PARTIAL_FRAMES",
                partial.status == "stopped" && partial.frames == 1
                && QFileInfo(QDir(partial.directory).filePath("depth.bin")).size() == 2);
            DepthMeasurement::Job offline;
            const auto denied = DepthMeasurement::recordGemini({output.path(), "gemini335", {}, 30, 0}, offline);
            check("MEASUREMENT_OFFLINE_DISALLOWS_GEMINI_CAPTURE",
                denied.status == "failed" && denied.frames == 0 && denied.detail.contains("offline"));
        } else {
            check("MEASUREMENT_OFFLINE_OUTPUT_DIRECTORY_CREATED", false);
        }
    }
    {
        // Compare with the original public Qt conversion, especially around
        // every hue rounding boundary and the user range/invalid-value rules.
        bool hues=true,ranges=true;quint32 random=0x2834af17;
        for(int i=0;i<=24000;++i)for(float offset:{-.501f,-.5f,-.499f,0.f,.499f,.5f,.501f}){
            const float hue=std::clamp((float(i)+offset)/36000.f,0.f,2.f/3);
            hues&=DepthColorScale::hueColor(hue)==QColor::fromHsvF(hue,1,1).rgb();
        }
        const auto reference=[](float metres,double lo,double hi,bool valid,bool black){
            if(!valid||!std::isfinite(metres)||metres<=0||!std::isfinite(lo)||!std::isfinite(hi)||hi<=lo)return qRgb(0,0,0);
            if(black&&(metres<float(lo)||metres>float(hi)))return qRgb(0,0,0);
            return QColor::fromHsvF((1-std::clamp((double(metres)-lo)/(hi-lo),0.,1.))*2/3,1,1).rgb();
        };
        for(const auto range:{std::pair<double,double>{.01,3},{.01,11},{.37,2.19},{1,1},{3,1}}){
            for(int i=0;i<100000;++i){
                random=random*1664525u+1013904223u;
                const float metres=(int(random>>8)-0x400000)/float(0x800000)*12;
                for(bool black:{false,true})ranges&=DepthColorScale::color(metres,range.first,range.second,true,black)==reference(metres,range.first,range.second,true,black);
            }
            for(float metres:{0.f,-1.f,float(range.first),float(range.second),std::numeric_limits<float>::infinity(),std::numeric_limits<float>::quiet_NaN()})
                for(bool valid:{false,true})for(bool black:{false,true})
                    ranges&=DepthColorScale::color(metres,range.first,range.second,valid,black)==reference(metres,range.first,range.second,valid,black);
        }
        check("PALETTE_ALL_HUE_BOUNDARIES_MATCH_QT",hues);
        check("PALETTE_RANGE_AND_INVALID_PIXELS_MATCH_QT",ranges);
    }
    check("POINT_CLOUD_JET_MATCHES_ORBBEC_RGB_SAMPLES", PointCloudColorScale::jet(0.) == qRgb(0, 0, 127)
        && PointCloudColorScale::jet(64. / 255.) == qRgb(0, 128, 255)
        && PointCloudColorScale::jet(.5) == qRgb(127, 255, 127)
        && PointCloudColorScale::jet(.75) == qRgb(255, 127, 0)
        && PointCloudColorScale::jet(1.) == qRgb(127, 0, 0));
    check("POINT_CLOUD_JET_CLAMPS_OUT_OF_RANGE_Z", PointCloudColorScale::color(.005) == qRgb(0, 0, 127)
        && PointCloudColorScale::color(4.) == qRgb(127, 0, 0));
    {
        const auto z = [](double metres) { return metres; };
        const std::array<double, 7> samples{.45, .55, 0., .05, 11.,
            std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN()};
        const PointCloudColorScale::DynamicHistogram colors(samples, z);
        const PointCloudColorScale::DynamicHistogram noSamples(std::array<double, 1>{0.}, z);
        check("POINT_CLOUD_DYNAMIC_JET_EQUALIZES_ONLY_DEPTHS_IN_RANGE",
            colors.color(.45) == PointCloudColorScale::jet(std::pow(.5, .65))
            && colors.color(.55) == qRgb(127, 0, 0) && colors.color(.05) == qRgb(0, 0, 127)
            && colors.color(11.) == qRgb(127, 0, 0)
            && colors.color(std::numeric_limits<double>::quiet_NaN()) == qRgb(0, 0, 0));
        check("POINT_CLOUD_DYNAMIC_JET_HANDLES_EMPTY_HISTOGRAM",
            noSamples.color(5.05) == PointCloudColorScale::jet(std::pow(.5, .65))
            && noSamples.color(0.) == qRgb(0, 0, 0));
    }
    settle(900);
    const auto docks=window.findChildren<QDockWidget *>(QString(),Qt::FindDirectChildrenOnly);
    check("MODULE_COUNT_BY_EDITION",docks.size()==5);
    check("NO_INFERENCE_BACKEND_SELECTOR",!window.findChild<QAction *>("inferenceDeviceAction"));
    check("NO_TENSORRT_PREVIEW_MENU",!window.findChild<QAction *>("tensorRtPreviewAction"));
    check("NO_DTOF_TUNER_UI",!window.findChild<RvTunerWidget *>());
    check("NO_INACTIVE_DEPTH_PAGES",!window.depth()->findChild<QWidget *>("depthMapCanvas")
        &&!window.depth()->findChild<QWidget *>("rvLiteSrDepthCanvas"));
    for(const auto *name:{"depthSourceControls","depthMapResolutionCombo","depthMapDisplayCombo",
                         "rvDepthResolution","rvDepthOnBoard","rvDepthMethod","rvColorOutput",
                         "rvLiteSrWhiteCounts","rvLiteSrInputRotation"})
        check(QString("NO_OBSOLETE_CONTROL_")+name,!window.depth()->findChild<QWidget *>(name));
    const auto *toolbar=window.findChild<QToolBar *>("sensorToolBar");
    const auto *viewMenu=window.findChild<QMenu *>("viewMenu");
    bool viewToggles=viewMenu;
    for(auto *dock:docks)viewToggles&=viewMenu&&viewMenu->actions().contains(dock->toggleViewAction());
    check("MODULES_AVAILABLE_ONLY_IN_VIEW_MENU",!toolbar&&viewToggles);
    for(const auto *name:{"tactileDock","depthMapDock","pointCloudDock","rtspCameraDock"})
        check(QString("DOCK_")+name,window.findChild<QDockWidget *>(name)!=nullptr);
    auto *gloveDock = window.findChild<QDockWidget *>("tactileGloveDock");
    const auto gloveMeshes = QDir(":/tactile-glove").entryList(QDir::Files, QDir::Name);
    check("GLOVE_MODULE_AND_RESOURCES_BY_EDITION", gloveDock && gloveMeshes == QStringList{QStringLiteral("left_glove_hollow.ply"), QStringLiteral("right_glove_hollow.ply")});
    {
        using namespace tactileGlove;
        checkTactileGloveSdk(check,path);
        bool layoutValid = true;
        bool compactRows = true;
        for (const auto hand : {Hand::Left, Hand::Right}) {
            const auto &glove = model(hand);
            std::array<int, 5> segments{};
            int pointCount = 0;
            layoutValid &= glove.valid && !glove.indices.isEmpty();
            for (const auto &region : glove.regions) {
                const auto &layout=tactileGlove::patchLayout(region.index);
                layoutValid &= region.points.size()==layout.sites.size();
                if (region.finger == Finger::Palm) {
                    layoutValid &= layout.nativeCount == 21 && layout.sites.size() == 65;
                } else {
                    segments[int(region.finger)] |= 1 << int(region.segment);
                    pointCount+=layout.nativeCount;
                    layoutValid &= layout.nativeCount==(region.segment==Segment::Tip ? region.finger==Finger::Thumb ? 26 : 18 : 8);
                }
                if (layout.nativeCount == 8 && region.points.size() >= 8) {
                    const auto root = region.footprint.front().position.toVector2D();
                    const auto across = region.footprint[FootprintSide - 1].position.toVector2D() - root;
                    const auto along = region.footprint[FootprintNodes - FootprintSide].position.toVector2D() - root;
                    for (int col = 0; col < 4; ++col) {
                        const auto base = root + across * (col / 3.f);
                        compactRows &= (region.points[col].position.toVector2D() - (base + .8f * along)).length() < .001f;
                        compactRows &= (region.points[4 + col].position.toVector2D() - (base + .2f * along)).length() < .001f;
                    }
                }
                for (const auto &point : region.points)
                    layoutValid &= point.position.z()>0 && std::abs(point.normal.lengthSquared()-1)<1e-4f;
            }
            layoutValid &= segments==std::array<int,5>{5,7,7,7,5} && pointCount==162;
        }
        check("GLOVE_PALM_POINT_LAYOUT", layoutValid);
        check("GLOVE_EIGHT_POINT_PHYSICAL_ROWS_CENTERED_AT_60_PERCENT_ON_BOTH_HANDS", layoutValid && compactRows);
        check("GLOVE_INTERPOLATES_XYZ_FROM_NATIVE_POINTS_AND_BASELINE", gloveInterpolatesOriginalReadings());
        check("GLOVE_STANDARD_4_BY_7_SITES_AND_CONTINUOUS_TIP_SHOULDERS", gloveStandardRowsAndTipShoulders());
        check("GLOVE_SHEAR_AXES_FOLLOW_MIRRORED_GRIDS_AND_OPPOSING_FORCES_CANCEL", gloveUsesLocalShearAxes());
        check("GLOVE_COVERAGE_GAP_SPACING_AND_BOUNDS_MATCH_BOTH_DENSITIES",
              gloveCoversPalmarSurfaces(out));
        checkGloveContactSpread(check, out);
        check("GLOVE_MEASURED_GAP_INTERPOLATES_WEAK_SIGNED_XYZ_ON_BOTH_HANDS_AND_DENSITIES", gloveInterpolatesMeasuredGaps());
        check("GLOVE_MEASURED_GAP_DRAWS_XYZ_AND_POINT_ARROWS_WITH_ZERO_FZ_AND_CLEARS_ON_RELEASE", gloveDrawsMeasuredGapArrows(path));
        check("GLOVE_THUMB_PHYSICAL_AND_INTERPOLATED_DOTS_CLEAR_SILHOUETTE_IN_DEFAULT_VIEW", gloveThumbPadsVisibleOnReset(out));
        check("GLOVE_NATIVE_STANDARD_AND_HEATMAP_AT_SAME_CAMERA_BOTH_HANDS", captureGlovePads(path));
        {
            QSettings prefs;
            const QString key = QStringLiteral("tactileGlove/display/pointsPerArray");
            const auto previous = prefs.value(key);
            for (int saved : {25, 45, 49, 81}) {
                prefs.setValue(key, saved);
                TactileGloveWidget restored;
                const auto *scene = restored.findChild<TactileGloveCanvas *>();
                const auto *density = restored.findChild<QComboBox *>("gloveDensity");
                check(QStringLiteral("GLOVE_RESTORES_DENSITY_%1").arg(saved), scene && scene->options().interpolated == (saved != 25)
                      && density && density->currentIndex() == (saved == 25 ? 0 : 1));
            }
            if (previous.isValid()) prefs.setValue(key, previous); else prefs.remove(key);
        }
        check("GLOVE_PALMAR_LOW_COST_RENDERING_PRESERVES_BACK_AT_BOTH_DENSITIES",
              gloveAddsPointsOnlyOnFront(path, out, true));
        check("GLOVE_PALMAR_STANDARD_RENDERING_PRESERVES_BACK_AT_BOTH_DENSITIES",
              gloveAddsPointsOnlyOnFront(path, out, false));
        check("LEFT_GLOVE_HAS_OPEN_RIM_AND_BLIND_POCKET", gloveHasBlindCuffPocket(model(Hand::Left)));
        check("RIGHT_GLOVE_HAS_OPEN_RIM_AND_BLIND_POCKET", gloveHasBlindCuffPocket(model(Hand::Right)));
        check("GLOVE_SHARES_MAGNETIC_DOTS_ARROWS_AND_POINT_INSPECTION", gloveUsesMagneticGlyphStyle(path));
        check("GLOVE_XYZ_RESULTANT_TAILS_AT_PATCH_CENTERS_ON_BOTH_HANDS_AND_DENSITIES", gloveResultantsStartAtPatchCenters());
        check("GLOVE_ARROW_PROJECTION_MATCHES_MAGNETIC_GAIN_AND_CAP", gloveUsesMagneticArrowScale());
        measureGloveRendering(out, false);
        measureGloveRendering(out, true);
        check("GLOVE_BOTH_HANDS_FOCUS_WITH_SMOOTH_BASE_FADE_RETARGET_AND_RESTORE", gloveFocusesEachFinger(path, out));
        check("GLOVE_PALM_RESTORES_MANUAL_ORBIT_PAN_ZOOM_AND_HAND_SWITCH_CANCELS_FOCUS", gloveRestoresManualView());
        checkGloveTransitionOverlays(check, path);
        checkGloveShearMode(check, path, out);
        checkPalmSurfaces(check);
        checkGlovePressureSurface(check, path);
        Simulation playable;
        playable.setPreset(Preset::Grip, 0);
        for (int i = 0; i <= 510; ++i) playable.tick(i * 20'000'000LL, 5000);
        check("GLOVE_50HZ_PRESERVES_TEN_SECONDS_OF_ORIGINAL_HISTORY", playable.history().size() == 501
              && playable.history().back().timeNs - playable.history().front().timeNs == 10'000'000'000);
        playable.setPreset(Preset::Grip, 0);
        const int gripArray = arrayIndex(Hand::Left, 3), gridCenter = patchLayout(3).referencePoint;
        playable.tick(40'000'000, 5000);
        const auto first = playable.latest()[gripArray][gridCenter];
        playable.tick(340'000'000, 5000);
        const auto trusted = playable.displayed()[gripArray][gridCenter];
        check("GLOVE_SIMULATED_AXES_EVOLVE_BY_ARRAY_AND_HAND", !tactile::sameForce(first, trusted)
            && !tactile::sameForce(trusted, playable.latest()[arrayIndex(Hand::Right, 3)][gridCenter])
            && !tactile::sameForce(trusted, playable.latest()[gripArray + 1][gridCenter]));
        playable.tick(650'000'000, 1);
        check("GLOVE_JUMP_LIMIT_HOLDS_MODEL_HISTORY_BUT_UPDATES_TABLE", playable.holding() && playable.rejected() == 1
            && playable.history().size() == 2 && tactile::sameForce(trusted, playable.displayed()[gripArray][gridCenter])
            && !tactile::sameForce(trusted, playable.latest()[gripArray][gridCenter]));
        playable.tare();
        check("GLOVE_TARE_AND_XY_NOISE", playable.tared() && playable.history().empty()
            && tactile::sameForce(displayForce(playable.displayed()[gripArray][gridCenter], playable.baseline()[gripArray][gridCenter], 150), {})
            && tactile::sameForce(displayForce({100, 151, 34}, {}, 150), {0, 151, 34}));

        if (gloveDock) {
            const auto dockState = window.saveState(1);
            check("GLOVE_DOCK_HIDDEN_ON_FIRST_RUN", gloveDock->isHidden());
            gloveDock->toggleViewAction()->trigger();
            settle(80);
            auto *gloveWidget = qobject_cast<TactileGloveWidget *>(gloveDock->widget());
            auto *scene = gloveDock->findChild<TactileGloveCanvas *>();
            auto *display = gloveDock->findChild<QPushButton *>("gloveDisplaySettings");
            auto *connection = gloveDock->findChild<QPushButton *>("gloveConnectionSettings");
            auto *connectButton = gloveDock->findChild<QPushButton *>("gloveConnect");
            auto *hands = gloveDock->findChild<QButtonGroup *>("gloveHandSelection");
            auto *fold = gloveDock->findChild<QToolButton *>("gloveFoldHands");
            auto *preset = gloveDock->findChild<QComboBox *>("gloveSimulationPreset");
            auto *arrays = gloveDock->findChild<QComboBox *>("gloveArraySelection");
            auto *table = gloveDock->findChild<QTableWidget *>("gloveArrayValues");
            auto *curve = gloveDock->findChild<QWidget *>("gloveForceCurves");
            auto *curveTotal = gloveDock->findChild<QPushButton *>("glovePlotResultant");
            check("GLOVE_OPENS_FROM_VIEW_MENU", gloveDock->isVisible() && scene && scene->isVisible());
            check("GLOVE_DEFAULT_SIMULATION_NEEDS_NO_LISTENER", display && !display->isChecked()
                && connection && connection->isChecked() && connectButton && !connectButton->isEnabled());
            check("GLOVE_HAND_CARDS_AND_PRESET_CONTROLS", hands && hands->buttons().size() == 3 && hands->checkedId() == int(DisplayHands::Both)
                && fold && preset && preset->count() == 4 && preset->currentIndex() == int(Preset::FingertipContact));
            check("GLOVE_DEFAULT_INDEX_TIP_HAS_18_PHYSICAL_POINTS", arrays && arrays->count() == ArrayCount
                && arrays->itemData(0) == arrayIndex(Hand::Left, 0) && arrays->itemData(RegionsPerHand) == arrayIndex(Hand::Right, 0)
                && table && table->rowCount() == 18 && table->item(17, 0)->text() == QStringLiteral("P18") && curve && curveTotal);
            if (gloveWidget && scene && display && connection && hands && fold && preset && arrays && table && curve && curveTotal) {
                const auto previousLanguage = language.language();
                language.setLanguage(LanguageManager::Language::SimplifiedChinese, false);
                gloveDock->setFloating(true);
                gloveDock->resize(1150, 810);
                settle(150);
                auto *bothButton = hands->button(int(DisplayHands::Both));
                auto *leftButton = hands->button(int(DisplayHands::Left));
                auto *rightButton = hands->button(int(DisplayHands::Right));
                check("GLOVE_CHINESE_CONTROLS", gloveDock->windowTitle() == QStringLiteral("触觉手套")
                    && display->text() == QStringLiteral("显示设置") && bothButton->text() == QStringLiteral("双手"));
                check("GLOVE_CARDS_SHOW_LEFT_RIGHT_AND_TWO_SEPARATE_PALMS", gloveCardShowsHand(leftButton, DisplayHands::Left)
                      && gloveCardShowsHand(rightButton, DisplayHands::Right) && gloveCardShowsHand(bothButton, DisplayHands::Both));
                const auto cards = leftButton->geometry().united(rightButton->geometry()).united(bothButton->geometry());
                check("GLOVE_HAND_CARD_SCREENSHOT", leftButton->parentWidget()->grab(cards).save(path + ".glove-hand-cards.png"));
                fold->click();
                check("GLOVE_CARD_RAIL_FOLDS_WITHOUT_CHANGING_SELECTION", bothButton->isHidden()
                    && leftButton->isHidden() && rightButton->isHidden() && hands->checkedId() == int(DisplayHands::Both));
                fold->click();
                const auto previousOptions = scene->options();
                auto surfaceOnly = previousOptions;
                surfaceOnly.spatialReadings = false;
                scene->setOptions(surfaceOnly);
                bool selectedEachRegion = true;
                for (const auto hand : {Hand::Left, Hand::Right}) {
                    const auto other = hand == Hand::Right ? Hand::Left : Hand::Right;
                    const QVector3D offset((model(other).boundsSize.x() + 24) * (hand == Hand::Right ? .5f : -.5f), 0, 0);
                    for (const auto &region : model(hand).regions) {
                        if (region.finger != Finger::Index) continue;
                        scene->frontView();
                        const TactileProjection front(scene->size(), {}, scene->cameraDistance(), 0, 0);
                        clickGlove(*scene, front.project(region.footprint[FootprintNodes / 2].position + offset).toPointF(), true);
                        selectedEachRegion &= arrays->currentData().toInt() == arrayIndex(hand, region.index)
                            && table->rowCount() == patchLayout(region.index).nativeCount;
                    }
                }
                check("GLOVE_DOUBLE_CLICK_SELECTS_EACH_INDEX_REGION_WITHOUT_VISIBLE_POINTS", selectedEachRegion);
                const auto selectedArray = arrays->currentData();
                scene->frontView();
                clickGlove(*scene, {2, 2}, true);
                check("GLOVE_DOUBLE_CLICK_BACKGROUND_PRESERVES_THE_SELECTED_REGION", arrays->currentData() == selectedArray);
                scene->setOptions(previousOptions);
                scene->resetView();
                const double pairDistance = scene->cameraDistance();
                preset->setCurrentIndex(int(Preset::Grip));
                arrays->setCurrentIndex(arrays->findData(arrayIndex(Hand::Right, 5)));
                table->selectRow(gridCenter);
                const QString before = table->item(gridCenter, 3)->text();
                const auto firstPlot = curve->grab().toImage();
                const auto active = scene->grab().toImage();
                settle(730);
                check("GLOVE_ANIMATES_SCENE_VALUES_AND_CURVE_IN_PLACE",
                    table->item(gridCenter, 3)->text() != before && firstPlot != curve->grab().toImage()
                    && active != scene->grab().toImage() && std::abs(scene->cameraDistance() - pairDistance) < 1.);
                settle(1700);
                curveTotal->click();
                check("GLOVE_CURVE_SWITCHES_TO_SELECTED_ARRAY_RESULTANT", curveTotal->isChecked() && table->rowCount() == 8);
                curveTotal->click();
                check("GLOVE_BOTH_HANDS_SCREENSHOT", gloveDock->grab().save(path + ".glove-both.png"));

                leftButton->click();
                settle(180);
                const double leftDistance = scene->cameraDistance();
                const auto left = scene->grab().toImage();
                check("GLOVE_LEFT_CARD_SHOWS_15_LEFT_ARRAYS", arrays->count() == RegionsPerHand
                    && arrays->currentData().toInt() == arrayIndex(Hand::Left, 5));
                check("GLOVE_LEFT_HAND_SCREENSHOT", gloveDock->grab().save(path + ".glove-left.png"));
                rightButton->click();
                settle(180);
                const double rightDistance = scene->cameraDistance();
                const auto right = scene->grab().toImage();
                check("GLOVE_RIGHT_CARD_SHOWS_15_RIGHT_ARRAYS", arrays->count() == RegionsPerHand
                    && arrays->currentData().toInt() == arrayIndex(Hand::Right, 5));
                preset->setCurrentIndex(int(Preset::Pinch));
                check("GLOVE_RIGHT_HAND_SCREENSHOT", gloveDock->grab().save(path + ".glove-right.png"));
                bothButton->click();
                check("GLOVE_HAND_SWITCH_REFITS_VIEW", pairDistance > leftDistance && pairDistance > rightDistance
                    && arrays->count() == ArrayCount && std::abs(scene->cameraDistance() - pairDistance) < 1.
                    && !left.isNull() && !right.isNull() && left != right);

                auto *mode = gloveDock->findChild<QComboBox *>("gloveDisplayMode");
                auto *density = gloveDock->findChild<QComboBox *>("gloveDensity");
                auto *coverage = gloveDock->findChild<QPushButton *>("gloveFullFingerCoverage");
                auto *restColor = gloveDock->findChild<QPushButton *>("gloveModelColorAtRest");
                auto *shear = gloveDock->findChild<QPushButton *>("gloveShearResultant");
                auto *frameTimer = gloveDock->findChild<QTimer *>("gloveFrameTimer");
                auto *reverse = gloveDock->findChild<QPushButton *>("gloveReverseZArrows");
                auto *pointArrows = gloveDock->findChild<QPushButton *>("glovePointArrows");
                auto *resultant = gloveDock->findChild<QPushButton *>("gloveResultantArrows");
                auto *components = gloveDock->findChild<QPushButton *>("gloveComponentArrows");
                auto *showStatus = gloveDock->findChild<QPushButton *>("gloveShowStatus");
                auto *hideReadings = gloveDock->findChild<QPushButton *>("gloveHideReadings");
                auto *opacity = gloveDock->findChild<QSlider *>("gloveModelOpacity");
                auto *gain = gloveDock->findChild<QDoubleSpinBox *>("gloveArrowGain");
                auto *width = gloveDock->findChild<QDoubleSpinBox *>("gloveArrowWidthGain");
                auto *resultantSize = gloveDock->findChild<QDoubleSpinBox *>("gloveResultantSizeGain");
                auto *settingsPanel = gloveDock->findChild<QWidget *>("gloveDisplayPanel");
                auto *detailsScroll = gloveDock->findChild<QScrollArea *>("gloveDetailsScroll");
                auto *splitter = gloveDock->findChild<QSplitter *>("gloveContentSplitter");
                auto *magnetic = window.tactile()->display();
                auto *magneticGain = magnetic->findChild<QDoubleSpinBox *>("tactileArrowGain");
                auto *magneticWidth = magnetic->findChild<QDoubleSpinBox *>("tactileArrowWidthGain");
                auto *magneticResultant = magnetic->findChild<QDoubleSpinBox *>("tactileResultantSizeGain");
                check("GLOVE_DISPLAY_SETTINGS_INCLUDE_NATIVE_AND_INTERPOLATED_GRIDS", mode && density && density->isEnabled()
                    && density->count() == 3 && density->itemText(1) == QStringLiteral("标准插值")
                    && density->itemText(2) == QStringLiteral("稠密插值")
                    && !density->model()->flags(density->model()->index(2, 0)).testFlag(Qt::ItemIsEnabled)
                    && coverage && !coverage->isChecked() && restColor && restColor->isChecked() && restColor->parentWidget()->isHidden()
                    && shear && shear->accessibleName() == QStringLiteral("切向力合力") && reverse && pointArrows && resultant && components
                    && showStatus && hideReadings && opacity && gain && width && resultantSize && settingsPanel && detailsScroll && splitter);
                check("MAGNETIC_GAIN_CONTROLS_AVAILABLE", magneticGain && magneticWidth && magneticResultant);
                if (mode && density && coverage && restColor && shear && reverse && pointArrows && resultant && components && showStatus && hideReadings && opacity && gain && width && resultantSize
                    && settingsPanel && detailsScroll && splitter && magneticGain && magneticWidth && magneticResultant) {
                    const auto controls = gloveWidget->findChildren<QWidget *>();
                    check("GLOVE_REMOVES_HOVER_GUIDES_AND_KEEPS_ACCESSIBLE_CONTROL_NAMES",
                          std::all_of(controls.begin(), controls.end(), [](const auto *w) { return w->toolTip().isEmpty(); })
                          && !fold->accessibleName().isEmpty() && coverage->accessibleName() == QStringLiteral("整指覆盖"));
                    preset->setCurrentIndex(int(Preset::Grip));
                    coverage->setChecked(true);
                    settle(120);
                    check("GLOVE_50HZ_SAMPLE_SCENE_AND_CURVE_WITH_NATIVE_COVERAGE", measureGloveRefresh(frameTimer, scene, curve, 8, out));
                    density->setCurrentIndex(1);
                    settle(120);
                    check("GLOVE_50HZ_SAMPLE_SCENE_AND_CURVE_WITH_STANDARD_COVERAGE", measureGloveRefresh(frameTimer, scene, curve, int(patchLayout(5).sites.size()), out));
                    mode->setCurrentIndex(mode->findData(QStringLiteral("normalHeatmapShear")));
                    check("GLOVE_HEATMAP_LIVE_BOTH_HANDS", measureGloveRefresh(frameTimer, scene, curve, int(patchLayout(5).sites.size()), out));
                    mode->setCurrentIndex(0);
                    density->setCurrentIndex(0);
                    coverage->setChecked(false);
                    display->click();
                    settle(80);
                    gloveWidget->setRenderingActive(false);
                    curveTotal->setChecked(true);
                    const auto chartValues = [&] {
                        QStringList values;
                        for (auto *label : gloveWidget->findChildren<QLabel *>()) {
                            const auto text = label->text();
                            if (text.startsWith("X ") || text.startsWith("Y ") || text.startsWith("Z ")) values.append(text);
                        }
                        return values;
                    };
                    const auto nativeResultant = chartValues();
                    const auto nativeScene = scene->grab().toImage();
                    density->setCurrentIndex(1);
                    check("GLOVE_STANDARD_SCENE_AND_TABLE_PRESERVE_NATIVE_RESULTANT", scene->options().interpolated
                        && table->rowCount() == int(patchLayout(5).sites.size()) && table->item(8, 0)->text() == QStringLiteral("I1")
                        && table->item(int(patchLayout(5).sites.size()) - 1, 0)->text() == QStringLiteral("I20") && nativeScene != scene->grab().toImage()
                        && nativeResultant.size() == 3 && nativeResultant == chartValues()
                        && QSettings().value("tactileGlove/display/density").toString() == "standard");
                    const auto arrayOnly = scene->grab().toImage();
                    coverage->setChecked(true);
                    const auto fullStandard = scene->grab().toImage();
                    check("GLOVE_COVERAGE_ONLY_ADDS_DISPLAY_POINTS", scene->options().fullFingerCoverage && fullStandard != arrayOnly
                          && table->rowCount() == int(patchLayout(5).sites.size()) && arrays->count() == ArrayCount && nativeResultant == chartValues()
                          && QSettings().value("tactileGlove/display/gloveFullFingerCoverage").toBool());
                    fullStandard.save(path + ".glove-full-standard.png");
                    density->setCurrentIndex(0);
                    const auto full25 = scene->grab().toImage();
                    check("GLOVE_COVERAGE_DENSITY_SWITCH_PRESERVES_NATIVE_READINGS", full25 != nativeScene && full25 != fullStandard
                          && scene->options().fullFingerCoverage && table->rowCount() == 8 && nativeResultant == chartValues());
                    full25.save(path + ".glove-full-25.png");
                    coverage->setChecked(false);
                    check("GLOVE_DISABLING_COVERAGE_RESTORES_ARRAYS_ONLY", scene->grab().toImage() == nativeScene);
                    density->setCurrentIndex(1);
                    curveTotal->setChecked(false);
                    table->selectRow(int(patchLayout(5).sites.size()) - 1);
                    const auto denseCurve = curve->grab().toImage();
                    table->selectRow(8);
                    check("GLOVE_INTERPOLATED_POINTS_SELECT_DISTINCT_CURVES", denseCurve != curve->grab().toImage());
                    table->selectRow(int(patchLayout(5).sites.size()) - 1);
                    density->setCurrentIndex(0);
                    check("GLOVE_COLLAPSES_SELECTION_TO_NATIVE_POINT", table->rowCount() == 8 && table->currentRow() == 7
                        && !scene->options().interpolated);
                    const auto sameGainControl = [](const QDoubleSpinBox *a, const QDoubleSpinBox *b) {
                        return a->minimum() == b->minimum() && a->maximum() == b->maximum()
                            && a->singleStep() == b->singleStep() && a->decimals() == b->decimals()
                            && a->size() == b->size() && a->toolTip().isEmpty() && !b->toolTip().isEmpty();
                    };
                    check("GLOVE_GAIN_CONTROL_FORMAT_MATCHES_MAGNETIC", sameGainControl(gain, magneticGain)
                        && sameGainControl(width, magneticWidth) && sameGainControl(resultantSize, magneticResultant));
                    const double savedMagneticGain = magneticGain->value(), savedMagneticWidth = magneticWidth->value();
                    const double savedMagneticResultant = magneticResultant->value();
                    const double savedGloveGain = gain->value(), savedGloveWidth = width->value(), savedGloveResultant = resultantSize->value();
                    magneticGain->setValue(7.5);
                    magneticWidth->setValue(2.3);
                    magneticResultant->setValue(3.2);
                    check("MAGNETIC_GAIN_EDITS_ARE_LOCAL_TO_ITS_MODULE", gain->value() == savedGloveGain
                        && width->value() == savedGloveWidth && resultantSize->value() == savedGloveResultant);
                    const auto originalDrawing = scene->grab().toImage();
                    pointArrows->setChecked(true);
                    components->setChecked(false);
                    resultant->setChecked(false);
                    reverse->setChecked(true);
                    opacity->setValue(73);
                    gain->setValue(2.);
                    width->setValue(1.5);
                    resultantSize->setValue(1.8);
                    QSettings preferences;
                    check("GLOVE_GAIN_EDITS_AND_PREFERENCES_ARE_MODULE_LOCAL", magneticGain->value() == 7.5
                        && magneticWidth->value() == 2.3 && magneticResultant->value() == 3.2
                        && preferences.value("tactile/display/arrowGain").toDouble() == 7.5
                        && preferences.value("tactile/display/arrowWidthGain").toDouble() == 2.3
                        && preferences.value("tactile/display/resultantSizeGain").toDouble() == 3.2
                        && preferences.value("tactileGlove/display/gloveArrowGain").toDouble() == 2
                        && preferences.value("tactileGlove/display/gloveArrowWidthGain").toDouble() == 1.5
                        && preferences.value("tactileGlove/display/gloveResultantSizeGain").toDouble() == 1.8);
                    magneticGain->setValue(savedMagneticGain);
                    magneticWidth->setValue(savedMagneticWidth);
                    magneticResultant->setValue(savedMagneticResultant);
                    const auto &options = scene->options();
                    check("GLOVE_FORCE_SETTINGS_UPDATE_SCENE", options.pointArrows && !options.componentArrows && !options.resultantArrows
                        && options.reverseZ && options.opacity == .73 && options.gain == 2. && options.arrowWidth == 1.5
                        && options.resultantSize == 1.8 && originalDrawing != scene->grab().toImage());
                    scene->frontView();
                    const double arrowFit = scene->cameraDistance();
                    mode->setCurrentIndex(1);
                    check("GLOVE_DOT_MATRIX_DISABLES_FORCE_ARROW_OPTIONS", scene->options().mode == DisplayMode::DotMatrix
                        && !pointArrows->isEnabled() && !components->isEnabled() && !resultant->isEnabled()
                        && scene->cameraDistance() > arrowFit);
                    mode->setCurrentIndex(mode->findData(QStringLiteral("normalShear")));
                    check("GLOVE_NORMAL_SHEAR_MODE_SELECTS_AND_PERSISTS", scene->options().mode == DisplayMode::NormalShear
                        && mode->currentText() == QStringLiteral("法向力与切向力")
                        && preferences.value("tactileGlove/display/mode").toString() == QStringLiteral("normalShear")
                        && !pointArrows->isEnabled() && !components->isEnabled() && !resultant->isEnabled()
                        && !reverse->isEnabled() && gain->isEnabled() && width->isEnabled() && resultantSize->isEnabled());
                    curveTotal->setChecked(true);
                    const auto shearTotal = chartValues();
                    density->setCurrentIndex(1);
                    coverage->setChecked(true);
                    check("GLOVE_SHEAR_ARRAY_CURVE_INDEPENDENT_OF_INTERPOLATION",
                          shearTotal.size() == 3 && shearTotal == chartValues());
                    mode->setCurrentIndex(mode->findData(QStringLiteral("normalHeatmapShear")));
                    check("GLOVE_HEATMAP_PERSISTS_WITH_SAME_SHEAR_CONTROLS_AND_CURVE",
                          scene->options().mode == DisplayMode::NormalHeatmapShear && mode->currentText() == QStringLiteral("法向力热图与切向力")
                          && preferences.value("tactileGlove/display/mode").toString() == QStringLiteral("normalHeatmapShear")
                          && !reverse->isEnabled() && !pointArrows->isEnabled() && !components->isEnabled() && !resultant->isEnabled()
                          && width->isEnabled() && resultantSize->isEnabled() && chartValues() == shearTotal);
                    const bool defaultRestColor = restColor->isVisible() && restColor->accessibleName() == QStringLiteral("零受力显示模型原色")
                        && !scene->heatmapScaleStops().isEmpty();
                    restColor->setChecked(false);
                    {
                        TactileGloveWidget restored;
                        const auto *reopened = restored.findChild<TactileGloveCanvas *>();
                        check("GLOVE_HEATMAP_IDLE_COLOR_CONTROL_AND_LEGEND_PERSIST_ON_REOPEN", defaultRestColor
                              && scene->heatmapScaleStops().isEmpty() && reopened && !reopened->options().modelColorAtRest
                              && !preferences.value("tactileGlove/display/gloveModelColorAtRest", true).toBool());
                    }
                    restColor->setChecked(true);
                    check("GLOVE_SHEAR_DEFAULTS_OFF_ONLY_FOR_XYZ", gloveShearChoicesMatch(*gloveWidget, {false, true, true, true}));
                    const std::array<bool, 4> choices{true, false, true, false};
                    bool immediate = true;
                    for (int i = 0; i < int(choices.size()); ++i) {
                        mode->setCurrentIndex(i);
                        const auto before = chartValues();
                        const bool wasOn = shear->isChecked();
                        shear->click();
                        immediate &= shear->isVisible() && scene->options().shearArrows != wasOn && chartValues() == before;
                        if (shear->isChecked() != choices[i]) shear->click();
                    }
                    check("GLOVE_SHEAR_TOGGLE_UPDATES_ONLY_THE_OVERLAY_IN_EACH_MODE", immediate);
                    check("GLOVE_SHEAR_CHOICES_SURVIVE_MODE_SWITCHES", gloveShearChoicesMatch(*gloveWidget, choices));
                    {
                        TactileGloveWidget restored;
                        const auto *reopened = restored.findChild<TactileGloveCanvas *>();
                        check("GLOVE_SHEAR_CHOICES_RESTORE_INDEPENDENTLY_ON_REOPEN", reopened
                              && reopened->options().mode == DisplayMode::NormalHeatmapShear && !reopened->options().shearArrows
                              && gloveShearChoicesMatch(restored, choices));
                    }
                    coverage->setChecked(false);
                    density->setCurrentIndex(0);
                    curveTotal->setChecked(false);
                    mode->setCurrentIndex(0);
                    check("GLOVE_XYZ_SWITCHES_RESTORED_AFTER_SHEAR", pointArrows->isEnabled() && pointArrows->isChecked()
                        && !components->isChecked() && !resultant->isChecked() && reverse->isEnabled() && reverse->isChecked());
                    showStatus->setChecked(true);
                    const auto *status = gloveDock->findChild<QLabel *>("gloveSimulationStatus");
                    check("GLOVE_STATUS_IDENTIFIES_SIMULATION", status && !status->isHidden()
                        && status->text().contains(QStringLiteral("模拟数据")));
                    hideReadings->setChecked(true);
                    check("GLOVE_HIDES_ARRAY_CURVE_AND_VALUES_TOGETHER", !curve->isVisible() && !table->isVisible());
                    connection->setChecked(false);
                    showStatus->setChecked(false);
                    gloveDock->resize(1150, 1060);
                    settle(110);
                    const auto top = settingsPanel->mapTo(detailsScroll->widget(), QPoint()).y();
                    const auto controlY = [&](const QWidget *control) { return control->mapTo(settingsPanel, QPoint()).y(); };
                    check("GLOVE_HIDDEN_READINGS_LEAVE_SETTINGS_AT_CONTENT_HEIGHT", settingsPanel->isVisible() && top == 0
                        && settingsPanel->height() <= settingsPanel->sizeHint().height() + 2
                        && detailsScroll->viewport()->height() >= settingsPanel->height() + 120
                        && controlY(resultant) == controlY(components) && controlY(pointArrows) == controlY(showStatus));
                    check("GLOVE_SETTINGS_ONLY_PANE_DEFAULTS_TO_CONTENT_WIDTH", settingsPanel->width() <= settingsPanel->sizeHint().width() + 40
                        && detailsScroll->horizontalScrollBar()->maximum() == 0);
                    check("GLOVE_COMPACT_DISPLAY_SETTINGS_SCREENSHOT", gloveDock->grab().save(path + ".glove-compact-settings.png"));
                    display->setChecked(false);
                    settle(30);
                    check("GLOVE_HIDING_ALL_SIDEBAR_PANELS_LEAVES_ONLY_THE_HAND_CARDS", detailsScroll->isHidden() && !bothButton->isHidden());
                    connection->setChecked(true);
                    settle(30);
                    display->setChecked(true);
                    settle(30);
                    check("GLOVE_REOPENED_DISPLAY_SETTINGS_FIT_WITH_READINGS_HIDDEN", settingsPanel->isVisible()
                        && detailsScroll->horizontalScrollBar()->maximum() == 0);
                    connection->setChecked(false);
                    gloveDock->resize(620, 960);
                    settle(70);
                    check("GLOVE_NARROW_DOCK_STACKS_VIEW_AND_SETTINGS", splitter->orientation() == Qt::Vertical);
                    gloveDock->resize(1150, 960);
                    const int maximumHeight = detailsScroll->maximumHeight();
                    detailsScroll->setMaximumHeight(260);
                    settle(70);
                    auto *editor = gain->findChild<QLineEdit *>();
                    auto *scrollbar = detailsScroll->verticalScrollBar();
                    if (editor) editor->setFocus(Qt::OtherFocusReason);
                    scrollbar->setValue(0);
                    if (editor) {
                        const auto center = editor->rect().center();
                        QWheelEvent wheel(center, editor->mapToGlobal(center), {}, QPoint(0, -120),
                            Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
                        QApplication::sendEvent(editor, &wheel);
                    }
                    const bool wheelScroll = editor && gain->value() == 2. && scrollbar->value() > 0
                        && splitter->orientation() == Qt::Horizontal;
                    if (!wheelScroll) out << "Glove settings viewport " << detailsScroll->viewport()->width() << 'x'
                        << detailsScroll->viewport()->height() << ", scrollbar " << scrollbar->value() << '/'
                        << scrollbar->maximum() << ", gain " << gain->value() << Qt::endl;
                    check("GLOVE_WHEEL_SCROLLS_SETTINGS_INSTEAD_OF_EDITING_A_FOCUSED_GAIN", wheelScroll);
                    scrollbar->setValue(0);
                    detailsScroll->setMaximumHeight(maximumHeight);
                    hideReadings->setChecked(false);
                    gloveDock->resize(1150, 810);
                    settle(160);
                    check("GLOVE_DISPLAY_SETTINGS_SCREENSHOT", gloveDock->grab().save(path + ".glove-settings.png"));
                    display->setChecked(false);
                    gloveWidget->setRenderingActive(true);
                }

                orbitUnderGlove(scene);
                const auto cuffs = scene->grab().toImage();
                check("GLOVE_BOTH_CUFFS_ROTATE_INTO_VIEW", !cuffs.isNull() && cuffs != active
                    && gloveDock->grab().save(path + ".glove-cuffs.png"));
                rightButton->click();
                orbitUnderGlove(scene);
                const QPoint center = scene->rect().center();
                QWheelEvent zoom(center, scene->mapToGlobal(center), {}, QPoint(0, 240),
                                 Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
                QApplication::sendEvent(scene, &zoom);
                check("GLOVE_CUFF_DETAIL_SCREENSHOT", gloveDock->grab().save(path + ".glove-cuff-detail.png"));
                bothButton->click();
                language.setLanguage(previousLanguage, false);
            }
            gloveDock->setFloating(false);
            window.restoreState(dockState, 1);
        }
    }
    auto *models=window.findChild<QComboBox *>("rvDepthModel");
    const QString visibleHostModel=QLatin1String(RvCameraView::DepthPro2Model);
    const QString visibleHostScheme=QLatin1String(RvSessionController::HostAssistImagingScheme);
    const QString uniDepthG=QLatin1String(RvSessionController::GlobalRgbImagingScheme);
    const QString uniDepthB=QLatin1String(RvSessionController::ReuseLatestTofImagingScheme);
    if (AppEdition::Customer) {
        const QString ordinary=QLatin1String(RvSessionController::Native48ExtendedIntegrationScheme);
        const QString high=QLatin1String(RvSessionController::Native48HighAccuracy1200KScheme);
        auto *session=window.session();
        QSettings settings;
        check("EXACT_IMAGING_SCHEMES", models && models->count()==2
            && models->itemData(0)==ordinary && models->itemData(1)==high);
        check("FIRST_RUN_USES_AVAILABLE_DEFAULT", session->currentImagingScheme()==ordinary
            && models && models->currentData()==ordinary && settings.value("depth/imagingScheme")==ordinary
            && session->userStopped() && !session->controlledSource());
        check("CUSTOMER_WINDOW_LABEL", window.windowTitle()==QStringLiteral("触想工作台（客户版）"));
        bool diagnosticsAbsent=true;
        for (const auto *name : {"depthPairedTofPoints", "depthPairedRgb", "depthDiagnosticRecord", "depthMonocularOnly"})
            diagnosticsAbsent &= !window.depth()->findChild<QWidget *>(name);
        check("CUSTOMER_HOST_DIAGNOSTICS_ABSENT", diagnosticsAbsent
            && window.depth()->startDiagnosticRecording(QFileInfo(path).absolutePath()).isEmpty());

        RvDeviceStore devices;
        const auto fixture=offlineRvDevice();
        devices.save({fixture}, fixture.id);
        session->reloadDeviceProfiles();
        auto *deviceAction=window.findChild<QAction *>("rvDeviceManagerAction");
        if (deviceAction) deviceAction->trigger();
        auto *manager=window.findChild<RvDeviceManagerDialog *>();
        check("CUSTOMER_USB_WITHOUT_HOST_ROTATION", manager && manager->findChild<QPushButton *>("rvDeviceConnectUsb")
            && manager->findChild<QPushButton *>("rvDeviceConnectProduct")
            && !manager->findChild<QComboBox *>("rvDeviceRotation"));
        if (manager) manager->hide();

        session->selectImagingScheme(high, {});
        bool rejected=session->currentImagingScheme()==high;
        QStringList excluded{visibleHostScheme,uniDepthG,uniDepthB};
        for (const auto &preset : RvDtofCandidates::SensorDepthPresets)
            excluded.append(QLatin1String(preset.id));
        for (const auto &scheme : excluded) {
            session->selectImagingScheme(scheme, {});
            rejected &= models && models->findData(scheme)==-1 && session->currentImagingScheme()==high
                && settings.value("depth/imagingScheme")==high;
            settings.setValue("depth/imagingScheme", scheme);
            RvSessionController reopened;
            check("CUSTOMER_SAVED_SCHEME_FALLBACK_"+scheme, reopened.currentImagingScheme()==ordinary
                && settings.value("depth/imagingScheme")==ordinary && !reopened.assistDepthEnabled());
            settings.setValue("depth/imagingScheme", high);
        }
        check("OTHER_IMAGING_SCHEMES_ABSENT", rejected && !session->setDtofCandidate(RvCaptureContract::Native8, {}));
        session->setAssistDepthEnabled(true);
        session->setMonocularDisplay(true);
        session->setTofProjectionOffset({4, 7});
        check("CUSTOMER_HAS_NO_HOST_TOF_ALIGNMENT", session->tofProjectionOffset().isNull()
            && !window.depth()->findChild<QWidget *>("tofProjectionControls"));
        RvAssistDepth inference;
        inference.setEnabled(true);
        check("CUSTOMER_HOST_RUNTIME_DISABLED", !session->assistDepthEnabled() && !session->monocularDisplay()
            && !inference.enabled() && !RvAssistDepth::hostModelAvailable(visibleHostModel));

        settings.setValue("depth/imagingScheme", "board_native_tof48_high_accuracy");
        RvSessionController legacy;
        check("CUSTOMER_SAVED_BOARD_HIGH_ACCURACY", legacy.currentImagingScheme()==high
            && settings.value("depth/imagingScheme")==high);
        for (const auto &scheme : {ordinary, high}) {
            session->selectImagingScheme(scheme, {});
            QByteArray metres(48*32*4, 0);
            qToLittleEndian<quint32>(0x3f800000, metres.data());
            window.depth()->acceptRvDepth(metres, {{"width",48},{"height",32},
                {"depth_unit","sensor_radial_m_float32"},{"frame_id",1},{"generation",1}});
            const auto snapshot=window.depth()->snapshot();
            const auto *save=window.depth()->findChild<QPushButton *>("depthMapSave");
            check("CUSTOMER_NATIVE_DEPTH_AND_SAVE_"+scheme, models && models->currentData()==scheme
                && snapshot.metresFloat32LE==metres && snapshot.depthImage.size()==QSize(48,32)
                && save && save->isEnabled());
        }
        language.setLanguage(LanguageManager::Language::SimplifiedChinese, false);
        settle(100);
        check("CHINESE_IMAGING_SCHEMES", models && models->itemText(0)==QStringLiteral("板端推理")
            && models->itemText(1)==QStringLiteral("板端推理高精度"));
        language.setLanguage(LanguageManager::Language::English, false);
        settle(100);
        check("ENGLISH_IMAGING_SCHEMES", models && models->itemText(0)=="Board inference"
            && models->itemText(1)=="Board inference high accuracy");
        runMotionTests(window,language,path,check);
        out<<"RESULT "<<(pass?"PASS":"FAIL")<<Qt::endl;
        return pass?0:1;
    }
    check("EXACT_IMAGING_SCHEMES",models&&models->count()==25&&models->itemData(0)==visibleHostScheme
        &&models->itemData(1)==uniDepthG&&models->itemData(2)==uniDepthB
        &&models->itemData(3)==QLatin1String(RvSessionController::Native48ExtendedIntegrationScheme)
        &&models->itemData(4)==QLatin1String(RvSessionController::Native48HighAccuracy1200KScheme)
        &&models->itemData(5)=="board_native_tof8"&&models->itemData(6)=="board_native_tof8_high_accuracy"
        &&models->itemData(7)=="board_native_tof16"&&models->itemData(8)=="board_native_tof16_high_accuracy"
        &&models->itemData(9)==QLatin1String(RvSessionController::BenefitScheme)
        &&models->itemData(10)=="host_fusion640_s_1m"&&models->itemText(10)==QStringLiteral("Fusion640 Small · 0.05–1 m")
        &&models->itemData(11)=="host_fusion640_s_3m"&&models->itemText(11)==QStringLiteral("Fusion640 Small · 0.05–3 m")
        &&models->itemData(12)=="host_fusion640_m_1m"&&models->itemText(12)==QStringLiteral("Fusion640 Medium · 0.05–1 m")
        &&models->itemData(13)=="host_fusion640_m_3m"&&models->itemText(13)==QStringLiteral("Fusion640 Medium · 0.05–3 m")
        &&models->itemData(14)=="host_fusion640_l_1m"&&models->itemText(14)==QStringLiteral("Fusion640 Large · 0.05–1 m")
        &&models->itemData(15)=="host_fusion640_l_3m"&&models->itemText(15)==QStringLiteral("Fusion640 Large · 0.05–3 m")
        &&models->itemData(16)=="host_uni16_uplus_3m"&&models->itemText(16)==QStringLiteral("UniDepth U+ · 0.05–3 m")
        &&models->itemData(17)=="host_uni16_h_3m"&&models->itemText(17)==QStringLiteral("UniDepth H · 0.05–3 m")
        &&models->itemData(18)=="host_depthor_16_3m"&&models->itemText(18)==QStringLiteral("DEPTHOR Large · PyTorch · 0.05–3 m")
        &&models->itemData(19)=="host_depthor_l_trt_16_3m"&&models->itemText(19)==QStringLiteral("DEPTHOR Large · TensorRT · 0.05–3 m")
        &&models->itemData(20)=="host_depthor_s_trt_16_3m"&&models->itemText(20)==QStringLiteral("DEPTHOR Small · TensorRT · 0.05–3 m")
        &&models->itemData(21)=="host_depthor_l_edge_16_3m"&&models->itemText(21).startsWith("DEPTHOR Large")
        &&models->itemData(22)=="host_depthor_s_edge_16_3m"&&models->itemText(22).startsWith("DEPTHOR Small")
        &&models->itemData(23)=="host_depthor_l_near_16_3m"&&models->itemText(23).startsWith("DEPTHOR Large")
        &&models->itemData(24)=="host_depthor_s_near_16_3m"&&models->itemText(24).startsWith("DEPTHOR Small")
        &&models->maxVisibleItems()>=models->count());
    check("OTHER_IMAGING_SCHEMES_ABSENT",models
        &&models->findData("host_unidepth_wide_576_fp16_tof16")==-1
        &&models->findData("board_litesr_near_full_host_contour_hd")==-1
        &&models->findData("board_litesr_near_128x128_depth_only")==-1);
    check("NO_HOST_DIRECTION_OR_CORRECTION_SELECTORS",
          !window.depth()->findChild<QComboBox *>("rvAssistInputRotation")
          &&!window.depth()->findChild<QComboBox *>("rvUniDepthExperiment"));
    auto *session=window.session();
    check("HOST_RGB_PREPARATION_KEEPS_NEW_PAIR_AFTER_CANCELLATION",session->testHostHdPreparation());
    check("DEPTHPRO2_NATIVE48_DEFAULT_B",session->assistHostModel()==visibleHostModel&&session->assistExperiment()=="B");
    const QString ordinaryScheme=QLatin1String(RvSessionController::Native48ExtendedIntegrationScheme);
    const QString highAccuracyScheme=QLatin1String(RvSessionController::Native48HighAccuracy1200KScheme);
    const bool hostAvailable=session->hostInferencePreflightError().isEmpty();
    check("FIRST_RUN_USES_AVAILABLE_DEFAULT",session->currentImagingScheme()==(hostAvailable?visibleHostScheme:ordinaryScheme)
        &&models&&models->currentData()==session->currentImagingScheme()&&session->assistDepthEnabled()==hostAvailable);
    const QPoint factoryOffset(-36, 53);
    const auto *offsetLabel = window.depth()->findChild<QLabel *>("tofProjectionOffset");
    check("FIRST_RUN_TOF_ALIGNMENT", session->tofProjectionOffset() == factoryOffset
        && offsetLabel && offsetLabel->text().contains("-36") && offsetLabel->text().contains("53"));
    const QSettings firstRun;
    const auto initialPresentation=ImageDisplaySettings::shared();
    check("FIRST_RUN_PROFILE",firstRun.value("tactile/display/arrowGain").toDouble()==25
        &&firstRun.value("tactile/display/arrowWidthGain").toDouble()==1.2
        &&firstRun.value("tactile/display/resultantSizeGain").toDouble()==1.5
        &&firstRun.value("tactile/display/reverseZArrows").toBool()
        &&firstRun.value("tactile/serial/baud").toInt()==921600&&!firstRun.contains("tactile/serial/port")
        &&initialPresentation->rotationDegrees()==0&&initialPresentation->blackOutsideRange()
        &&initialPresentation->colorMinimum()==.01&&initialPresentation->colorMaximum()==3);
    check("STARTUP_CAPTURE_STOPPED",session->userStopped());
    RvDeviceStore initialDevices;
    check("FIRST_RUN_HAS_NO_TRUSTED_OR_ACTIVE_DEVICE",initialDevices.profiles().isEmpty()
        &&initialDevices.activeId().isEmpty()&&session->deviceProfile().id.isEmpty()
        &&!session->controlledSource());
    session->startAutomatically();
    check("FIRST_RUN_NO_HISTORICAL_SSH_PROBE",session->userStopped()&&!session->busy());
    // The remaining tests exercise the controls for an explicitly enrolled device.
    const auto fixture=offlineRvDevice();
    initialDevices.save({fixture},fixture.id);
    session->reloadDeviceProfiles();
    if (hostAvailable) {
        const auto index=models->model()->index(models->findData(visibleHostScheme),0);
        check("AVAILABLE_HOST_SCHEME_ENABLED_FOR_TRUSTED_CAMERA",models->model()->flags(index).testFlag(Qt::ItemIsEnabled));
        const QPoint adjusted(-28, 47);
        session->setTofProjectionOffset(adjusted);
        session->reloadDeviceProfiles();
        check("TOF_ALIGNMENT_SURVIVES_SAME_CAMERA_RELOAD", session->tofProjectionOffset() == adjusted);

        auto second = fixture;
        second.id = second.serial = QStringLiteral("0000000000000002");
        second.publicKey.clear();
        second.serviceInstance = QString(32, 'b');
        initialDevices.save({fixture, second}, second.id);
        session->reloadDeviceProfiles();
        check("NEW_CAMERA_USES_FACTORY_TOF_ALIGNMENT", session->tofProjectionOffset() == factoryOffset);
        {
            RvSessionController secondCamera;
            secondCamera.setTofProjectionOffset(QPoint(-14, 21));
        }
        {
            RvSessionController reopened;
            check("TOF_ALIGNMENT_RESTORED_AFTER_CLOSE", reopened.tofProjectionOffset() == QPoint(-14, 21));
            reopened.setTofProjectionOffset({});
        }
        {
            RvSessionController reopened;
            check("ZERO_TOF_ALIGNMENT_RESTORED_AFTER_CLOSE", reopened.tofProjectionOffset().isNull());
        }
        initialDevices.save({fixture}, fixture.id);
        session->reloadDeviceProfiles();
        check("RETURNING_CAMERA_RESTORES_ITS_TOF_ALIGNMENT", session->tofProjectionOffset() == adjusted);
        session->setTofProjectionOffset(factoryOffset);
    }
    {
        QTemporaryDir missingRuntime;
        QSettings settings;
        const auto oldRuntime=qEnvironmentVariableIsSet("RV_DEPTHPRO2_ROOT")
            ? std::optional<QByteArray>(qgetenv("RV_DEPTHPRO2_ROOT")) : std::nullopt;
        const auto oldScheme=settings.value("depth/imagingScheme");
        const auto restore=qScopeGuard([&]{
            if(oldRuntime)qputenv("RV_DEPTHPRO2_ROOT",*oldRuntime);
            else qunsetenv("RV_DEPTHPRO2_ROOT");
            settings.setValue("depth/imagingScheme",oldScheme);
        });
        check("MISSING_RUNTIME_FIXTURE_CREATED",missingRuntime.isValid());
        qputenv("RV_DEPTHPRO2_ROOT",QFile::encodeName(missingRuntime.path()));
        settings.setValue("depth/imagingScheme",visibleHostScheme);
        RvSessionController fallback;
        DepthMapWidget fallbackView;
        fallbackView.setSessionController(&fallback);
        const auto *fallbackMenu=fallbackView.findChild<QComboBox *>("rvDepthModel");
        const auto hostIndex=fallbackMenu->model()->index(fallbackMenu->findData(visibleHostScheme),0);
        const auto ordinaryIndex=fallbackMenu->model()->index(fallbackMenu->findData(ordinaryScheme),0);
        const auto highIndex=fallbackMenu->model()->index(fallbackMenu->findData(highAccuracyScheme),0);
        const auto reason=fallback.hostInferencePreflightError();
        check("UNAVAILABLE_HOST_DEFAULTS_TO_ORDINARY_BOARD",!reason.isEmpty()
            &&fallback.currentImagingScheme()==ordinaryScheme&&fallbackMenu->currentData()==ordinaryScheme
            &&fallback.userStopped()&&!fallback.assistDepthEnabled());
        check("UNAVAILABLE_HOST_MENU_IS_DISABLED_WITH_REASON",fallbackMenu->isEnabled()
            &&!fallbackMenu->model()->flags(hostIndex).testFlag(Qt::ItemIsEnabled)
            &&hostIndex.data(Qt::ToolTipRole).toString()==reason
            &&fallbackMenu->model()->flags(ordinaryIndex).testFlag(Qt::ItemIsEnabled)
            &&fallbackMenu->model()->flags(highIndex).testFlag(Qt::ItemIsEnabled));
        check("AUTOMATIC_BOARD_FALLBACK_PRESERVES_ASSIST_PREFERENCE",settings.value("depth/imagingScheme")==visibleHostScheme);
        fallback.selectImagingScheme(visibleHostScheme,{});
        check("UNAVAILABLE_HOST_SCHEME_CANNOT_BE_SELECTED",fallback.currentImagingScheme()==ordinaryScheme
            &&fallbackMenu->currentData()==ordinaryScheme);
        fallback.selectImagingScheme(ordinaryScheme,{});
        check("EXPLICIT_ORDINARY_SELECTION_AFTER_FALLBACK_IS_SAVED",settings.value("depth/imagingScheme")==ordinaryScheme);
        fallback.selectImagingScheme(highAccuracyScheme,{});
        RvSessionController savedHighAccuracy;
        check("UNAVAILABLE_HOST_PRESERVES_SAVED_HIGH_ACCURACY",savedHighAccuracy.currentImagingScheme()==highAccuracyScheme
            &&!savedHighAccuracy.assistDepthEnabled()&&savedHighAccuracy.dtofCandidateMode()==RvDtofCandidates::Native48HighAccuracy);
        auto *sdkAdapter = session->depthSdk();
        const auto restoreSdkMode = qScopeGuard([&] {
            if (sdkAdapter) sdkAdapter->setMode(RvDtofCandidates::sdkMode(session->dtofCandidateMode()));
        });
        for (const auto &preset : RvDtofCandidates::SensorDepthPresets) {
            const QString id = QLatin1String(preset.id);
            fallback.selectImagingScheme(id, {});
            RvSessionController restored;
            fallback.start();
            const bool sdkSelected = sdkAdapter && sdkAdapter->setMode(RvDtofCandidates::sdkMode(preset.mode))
                && sdkAdapter->currentImagingScheme() == id;
            check(QString("NATIVE_SENSOR_SCHEME_%1").arg(preset.sensorMode),
                fallback.currentImagingScheme() == id && restored.currentImagingScheme() == id
                && sdkSelected
                && fallbackMenu->currentData() == id && !fallback.hostHdAssist()
                && fallbackView.selectedWidth() == preset.grid && fallbackView.selectedHeight() == preset.grid
                && fallback.userStopped() && !fallback.busy());
        }
        auto *canvas = static_cast<RvDepthView *>(fallbackView.findChild<QWidget *>("rvNativeDepthCanvas"));
        check("NATIVE_TOF_GRID_CANVAS_AVAILABLE", canvas != nullptr);
        for (const int index : {0, 2}) {
            if (!canvas) break;
            const auto &preset = RvDtofCandidates::SensorDepthPresets[index];
            fallback.selectImagingScheme(QLatin1String(preset.id), {});
            const int width = preset.grid;
            QByteArray depth(width * width * 4, 0);
            for (int i = 0; i < width * width; ++i) {
                const float metres = i % width < width / 2 ? .5f : 2.5f;
                quint32 word;
                std::memcpy(&word, &metres, sizeof(word));
                qToLittleEndian(word, depth.data() + i * 4);
            }
            canvas->resize(320, 320);
            fallbackView.acceptRvDepth(depth, {{"width", width}, {"height", width},
                {"depth_unit", "sensor_radial_m_float32"}, {"native_order", true}, {"frame_id", 1}, {"generation", 1}});
            const auto snapshot = fallbackView.snapshot();
            const auto colors = canvas->presentationImage();
            const auto rendered = canvas->grab().toImage();
            const auto viewport = canvas->property("presentationRect").toRectF().adjusted(2, 2, -2, -2);
            const qreal pixelRatio = rendered.devicePixelRatio();
            const auto interior = QRectF(viewport.topLeft() * pixelRatio, viewport.size() * pixelRatio)
                .toAlignedRect().intersected(rendered.rect());
            QSet<QRgb> renderedColors;
            for (int y = interior.top(); y <= interior.bottom(); ++y)
                for (int x = interior.left(); x <= interior.right(); ++x)
                    renderedColors.insert(rendered.pixel(x, y));
            check(QString("SDK_TOF_%1_PAINTS_AND_SAVES_ORIGINAL_GRID").arg(width),
                colors.size() == QSize(width, width) && renderedColors.size() == 2
                && renderedColors == QSet<QRgb>{colors.pixel(0, 0), colors.pixel(width - 1, 0)}
                && snapshot.metresFloat32LE == depth && snapshot.depthImage.size() == QSize(width, width));
        }
        fallback.selectImagingScheme(highAccuracyScheme, {});
        check("NATIVE_SENSOR_SELECTION_RETURNS_TO_SDK_SCHEME", fallback.currentImagingScheme() == highAccuracyScheme
            && fallback.native48ExtendedIntegration() && fallbackView.selectedWidth() == 48 && fallbackView.selectedHeight() == 32);
    }
    {
        const auto &calibration=RvCameraStream::hdVgaCalibration();
        QImage decoded(2304,1296,QImage::Format_RGB888);
        for(int y=0;y<decoded.height();++y){
            auto *row=decoded.scanLine(y);
            for(int x=0;x<decoded.width();++x){
                row[3*x]=uchar((x+3*y)&255);
                row[3*x+1]=uchar((7*x+y)&255);
                row[3*x+2]=uchar((x/17+y/11)&255);
            }
        }
        const auto input=RvCameraStream::prepareHostDepthInput(decoded);
        const auto expected=RvCameraStream::prepareHd(decoded,calibration).copy(RvCameraView::TofPortraitRoi)
            .scaled(QSize(480,640),Qt::IgnoreAspectRatio,Qt::SmoothTransformation);
        check("DEPTHPRO2_INPUT_MATCHES_F6_PORTRAIT_ROI",input.size()==QSize(480,640)&&input==expected);
        const auto &runtime=RvCameraView::DepthPro2SRuntime;
        const auto &profile=runtime.view;
        check("PORTRAIT_F6_INTRINSICS",profile.inputSize()==profile.outputSize()
            &&profile.cx()==239.5&&profile.cy()==319.5&&std::abs(profile.focal-260.*480/324*4./3.)<1e-9);
        if(RvAssistDepth::preflightError(visibleHostModel).isEmpty()){
            RvAssistDepth worker;
            worker.setInputRotationDegrees(180);
            worker.setEnabled(true);
            int accepted=0;
            bool sameFrame=false;
            QObject::connect(&worker,&RvAssistDepth::resultReady,&window,
                [&](const QByteArray &depth,const QJsonObject &m,const QImage &camera,
                    quint64 epoch,const RvTofFrame &tof,const QByteArray &diagnostic){
                    ++accepted;
                    sameFrame=epoch==1&&tof.samples.isEmpty()&&camera==input
                        &&m["assist_host_model"]==visibleHostModel&&m["assist_engine_sha256"]==QLatin1String(runtime.engineSha)
                        &&depth.size()==profile.depthBytes()&&RvCameraView::validOutputGrid(m)
                        &&m["depth_K"].toArray()==RvCameraView::intrinsics(profile)
                        &&m["assist_input_rotation_degrees"]==180
                        &&m["assist_backend"]==QLatin1String(RvCameraView::DepthPro2Backend)&&m["dtof_present"]==false
                        &&m["assist_fusion_revision"]==QLatin1String(RvAssistFusion::DepthPro2PortraitRevision)
                        &&m["assist_fusion"].toObject()["fusion_mode"]=="monocular"
                        &&RvDepthDiagnostic::monocularDepth(diagnostic,m)==depth;
                    window.depth()->acceptAssistSnapshot(depth,m,camera,tof,diagnostic);
                });
            const auto planar=RvAssistDepth::preparePlanarInput(input);
            QElapsedTimer testClock;testClock.start();
            for(int frame=1;!accepted&&!worker.failed()&&testClock.elapsed()<15000;++frame){
                const auto ns=std::chrono::duration_cast<std::chrono::nanoseconds>(
                    std::chrono::steady_clock::now().time_since_epoch()).count();
                const QJsonObject source{{"source_protocol","HDA1"},{"source_transport","rtsp_h265"},
                    {"source_candidate_mode",RvCaptureContract::Native48},{"model","Native"},
                    {"source_rgb_width",2304},{"source_rgb_height",1296},{"rgb_width",480},{"rgb_height",640},
                    {"dtof_present",false},{"rectify_map_sha256",profile.mapSha},{"assist_camera_profile","wide"},
                    {"frame_id",frame},{"generation",1},{"host_decoded_monotonic_ns",double(ns)},
                    {"boot_id","abcdef01-2345-6789-abcd-ef0123456789"},{"work_mode","host_rgb"},{"assist_experiment","B"}};
                worker.submitHd(input,source,1,{},planar);
                settle(30);
            }
            check("DEPTHPRO2_TENSORRT_WORKER_PUBLISHES_SAME_FRAME",accepted>0&&sameFrame);
            const auto snapshot=window.depth()->snapshot();
            const auto *canvas=static_cast<RvDepthView *>(window.depth()->findChild<QWidget *>("rvAssistDepthCanvas"));
            check("DEPTHPRO2_PORTRAIT_DISPLAY_AND_SNAPSHOT",canvas&&canvas->presentationSize()==QSizeF(480,640)
                &&snapshot.depthImage.size()==QSize(480,640)&&snapshot.cameraImage==input
                &&snapshot.metresFloat32LE.size()==profile.depthBytes()
                &&snapshot.metadata["depth_K"].toArray()==RvCameraView::intrinsics(profile));
        }
    }
    // Clean installations exclude the research runtime. Its real preflight,
    // disabled menu and fallback were checked above. For the following injected
    // depth frames only, supply a successful preflight result to this one test
    // controller. Never fake the worker or change the result for reopened sessions.
    const auto initialErrors = session->m_hostInferenceStartupErrors;
    const auto restoreErrors = qScopeGuard([&] { session->m_hostInferenceStartupErrors = initialErrors; });
    if (!hostAvailable && qEnvironmentVariable("RV_TEST_OFFLINE_ONLY") == "1") {
        session->m_hostInferenceStartupErrors.insert(visibleHostModel, QString());
        session->selectImagingScheme(visibleHostScheme, {});
        check("OFFLINE_SYNTHETIC_DEPTH_VIEW_WITHOUT_INFERENCE_RUNTIME",
              session->currentImagingScheme() == visibleHostScheme && session->userStopped()
              && !RvAssistDepth::preflightError(visibleHostModel).isEmpty());
    }
    // A stored host preference survives fallback. A fresh controller may
    // activate it only when the actual runtime is available.
    const auto restoredHostPreference = [&](const RvSessionController &reopened) {
        return QSettings().value("depth/imagingScheme") == visibleHostScheme
            && reopened.currentImagingScheme() == (hostAvailable ? visibleHostScheme : ordinaryScheme)
            && reopened.assistDepthEnabled() == hostAvailable && reopened.assistExperiment() == "B";
    };
    {
        auto *dock = window.findChild<QDockWidget *>("pointCloudDock");
        auto *depthDock = window.findChild<QDockWidget *>("depthMapDock");
        check("POINT_CLOUD_TAB_WITH_DEPTH", dock && window.tabifiedDockWidgets(depthDock).contains(dock));
        if (dock) {
            dock->show();
            dock->raise();
            settle(80);
            auto *view = dock->findChild<RvPointCloudCanvas *>("rvPointCloudView");
            auto *instances = dock->findChild<SceneInstanceBuffer *>("rvPointCloudInstances");
            auto *depthInstances = dock->findChild<SceneInstanceBuffer *>("rvPointCloudDepthInstances");
            auto *mesh = view;
            auto *displayMode = dock->findChild<QComboBox *>("rvPointCloudDisplayMode");
            auto *colorMode = dock->findChild<QComboBox *>("rvPointCloudColorMode");
            auto *status = dock->findChild<QLabel *>("rvPointCloudStatus");
            auto *legend = dock->findChild<QLabel *>("rvPointCloudColorLegend");
            auto *pause = dock->findChild<QPushButton *>("rvPointCloudPause");
            auto *reset = dock->findChild<QPushButton *>("rvPointCloudReset");
            auto *diameter = dock->findChild<QDoubleSpinBox *>("rvPointCloudPointDiameter");
            auto *colorMinimum = dock->findChild<QDoubleSpinBox *>("rvPointCloudColorMinimum");
            auto *colorMaximum = dock->findChild<QDoubleSpinBox *>("rvPointCloudColorMaximum");
            auto *applyRange = dock->findChild<QPushButton *>("rvPointCloudColorApply");
            const auto pointCloudText = [](const char *text) {
                return QCoreApplication::translate("RvPointCloudWidget", text);
            };
            check("POINT_CLOUD_CAPTURE_PROMPT", status
                && status->text() == pointCloudText("Start capture in Depth Map or Camera raw video."));
            check("POINT_CLOUD_STOP_CONTROL", pause && pause->isEnabled() && !pause->isChecked()
                && pause->text() == pointCloudText("Stop point cloud"));
            check("POINT_CLOUD_WIDGET_READY", depthInstances && view && view->isVisible());
            check("POINT_CLOUD_DISPLAY_MODE_DEFAULTS_TO_POINTS", mesh && displayMode && displayMode->isEnabled()
                && displayMode->currentText() == pointCloudText("Points")
                && displayMode->count() == 2 && mesh->indexData().isEmpty());
            check("POINT_CLOUD_HAS_NO_ACCUMULATION_CONTROL", !dock->findChild<QPushButton *>("rvPointCloudAccumulate"));
            check("POINT_CLOUD_ASSISTED_DISPLAY_DEFAULTS", diameter && colorMinimum && colorMaximum && applyRange
                && diameter->isVisible() && diameter->value() == 2.4 && colorMinimum->value() == .01
                && colorMaximum->value() == 3.0 && !applyRange->isEnabled());
            check("POINT_CLOUD_COLOR_MODE_DEFAULTS_TO_FIXED_Z", colorMode && colorMode->count() == 2
                && colorMode->currentText() == pointCloudText("Fixed Z color range"));
            const auto ramp = legend ? legend->pixmap().toImage() : QImage{};
            check("POINT_CLOUD_LEGEND_USES_JET", ramp.size() == QSize(256, 1)
                && ramp.pixel(0, 0) == qRgb(0, 0, 127) && ramp.pixel(64, 0) == qRgb(0, 128, 255)
                && ramp.pixel(255, 0) == qRgb(127, 0, 0));
            if (instances && depthInstances && view && view->isVisible()
                && mesh && displayMode && colorMode && pause
                && diameter && colorMinimum && colorMaximum && applyRange) {
                session->selectImagingScheme("board_native_tof48", {});
                check("POINT_CLOUD_NATIVE_SHOWS_SHARED_RANGE_AND_HIDES_ASSISTED_DIAMETER", !diameter->isVisible()
                    && colorMinimum->isVisible() && colorMaximum->isVisible());
                const QString generation(32, 'a');
                RvTofFrame frame;
                frame.samples = QByteArray(48 * 32 * 4, 0);
                frame.metadata = {{"dtof_width", 48}, {"dtof_height", 32}, {"dtof_bytes", frame.samples.size()},
                    {"dtof_format", "range_uq2_u16le_snr_u8_valid_u8"}, {"dtof_range_unit", "0.25_mm"},
                    {"dtof_source", "tmf8829_ipc_first_peak"}, {"dtof_coordinate", "sensor_radial_native"},
                    {"protocol", "LSG2"}, {"work_mode", "dtof_candidate"}, {"candidate_mode", 24},
                    {"engine", "native-hd-capture-v1"}, {"model_sha256", ""}, {"capture_only", true},
                    {"depth_present", false}, {"photon_enabled", false}, {"dtof_fov_correction", 6},
                    {"generation", generation}, {"boot_id", "12345678-1234-1234-1234-123456789abc"},
                    {"frame_id", 1}, {"tof_sequence", 1}, {"tof_timestamp_ns", 1}, {"tof_reused", false},
                    {"raw_age_ms", 0}, {"tof_calibration", QJsonObject{{"schema", 1},
                        {"run_id", "dtof_" + generation}, {"sensor_fov_correction", 6},
                        {"processing_fov_correction", 6}, {"temporary_calibration", false}}}};
                const auto sample = [&frame](int index, quint16 range, char valid) {
                    qToLittleEndian(range, frame.samples.data() + index * 4);
                    frame.samples[index * 4 + 2] = 9;
                    frame.samples[index * 4 + 3] = valid;
                };
                sample(2, 2500, 1);
                sample(3, 8000, 0);
                sample(4, 0, 1);
                sample(32 * 48 - 1, 4300, 1);
                auto bad = frame;
                bad.metadata["tof_calibration"] = QJsonObject{};
                emit session->tofFrameReady(bad);
                check("POINT_CLOUD_REJECTS_UNBOUND_CALIBRATION", instances->count() == 0);
                emit session->tofFrameReady(frame);
                const auto &cal = RvAssistFusion::calibrationForFov(6);
                const auto expected = [&](int index) {
                    const double d = frame.distanceMm(index);
                    const auto &ray = cal.cameraRays[index];
                    return QVector3D(float(d * ray[0] + cal.translation[0] * 1000),
                                    -float(d * ray[1] + cal.translation[1] * 1000),
                                    -float(d * ray[2] + cal.translation[2] * 1000));
                };
                check("POINT_CLOUD_F6_XYZ_SKIPS_INVALID_AND_ZERO", instances->count() == 2
                    && (instances->instancePosition(0) - expected(2)).length() < .001f
                    && (instances->instancePosition(1) - expected(32 * 48 - 1)).length() < .001f);
                check("POINT_CLOUD_NATIVE_JET_USES_PROJECTED_Z", instances->count() == 2
                    && instances->instanceColor(0).rgb() == PointCloudColorScale::color(-expected(2).z() / 1000.)
                    && instances->instanceColor(0).rgb() != PointCloudColorScale::color(frame.distanceMm(2) / 1000.));

                auto sdkFrame = frame;
                sdkFrame.metadata["native_range_source"] = "sdk_radial_f32_and_quality";
                sdkFrame.metadata["generation"] = "sdk-run-opaque";
                sdkFrame.metadata["source_generation"] = "sdk-run-opaque";
                sdkFrame.metadata.remove("boot_id");
                sdkFrame.metadata.remove("tof_calibration");
                sdkFrame.sensorXyz.resize(sdkFrame.sampleCount());
                sdkFrame.sensorXyz[2] = {.125f, -.25f, .5f};
                sdkFrame.sensorXyz[3] = {.1f, .2f, 1.f}; // Invalid mask
                sdkFrame.sensorXyz[4] = {.2f, .1f, 1.f}; // Missing range
                emit session->tofFrameReady(sdkFrame);
                check("POINT_CLOUD_SDK_SENSOR_XYZ_IN_SCENE_MM", instances->count() == 1
                    && instances->instancePosition(0) == QVector3D(125, 250, -500));
                sdkFrame.sensorXyz.clear();
                emit session->tofFrameReady(sdkFrame);
                check("POINT_CLOUD_SDK_MISSING_XYZ_CLEARS_PREVIOUS_FRAME", instances->count() == 0);
                emit session->tofFrameReady(frame);

                const auto cameraDistance = [&] { return view->property("cameraDistance").toDouble(); };
                const double initialDistance = cameraDistance();
                const auto initialTarget = view->property("cameraTarget").value<QVector3D>();
                const auto checkFixedView = [&] {
                    return cameraDistance() == initialDistance
                        && view->property("cameraTarget").value<QVector3D>() == initialTarget;
                };
                const auto meshVisible = [&] { return view->property("meshVisible").toBool(); };
                const auto framebufferHasColor = [&](QRgb rgb) {
                    const auto image = view->grabFramebuffer().convertToFormat(QImage::Format_RGB32);
                    for (int y = 0; y < image.height(); ++y) {
                        const auto *line = reinterpret_cast<const QRgb *>(image.constScanLine(y));
                        for (int x = 0; x < image.width(); ++x)
                            if (line[x] == rgb)
                                return true;
                    }
                    return false;
                };
                const auto triangleCount = [&] { return mesh->indexData().size() / (3 * sizeof(quint32)); };
                const auto meshPosition = [&](int index) {
                    float xyz[3]{};
                    const qsizetype offset = qsizetype(index) * mesh->stride();
                    const auto vertices = mesh->vertexData();
                    if (offset + qsizetype(sizeof(xyz)) <= vertices.size())
                        std::memcpy(xyz, vertices.constData() + offset, sizeof(xyz));
                    return QVector3D(xyz[0], xyz[1], xyz[2]);
                };
                const auto meshColor = [&](int index) -> QRgb {
                    const auto vertices = mesh->vertexData();
                    const qsizetype offset = qsizetype(index) * mesh->stride() + sizeof(QVector3D);
                    float rgba[4]{};
                    if (offset + qsizetype(sizeof(rgba)) <= vertices.size())
                        std::memcpy(rgba, vertices.constData() + offset, sizeof(rgba));
                    return qRgb(qRound(rgba[0] * 255), qRound(rgba[1] * 255), qRound(rgba[2] * 255));
                };
                const auto waitForTriangles = [&](qsizetype expectedCount) {
                    QElapsedTimer timer;
                    timer.start();
                    while (triangleCount() != expectedCount && timer.elapsed() < 2000)
                        settle(10);
                    return triangleCount() == expectedCount;
                };
                sample(32 * 48 - 1, 22000, 1);
                frame.metadata["tof_sequence"] = 2;
                emit session->tofFrameReady(frame);
                settle(30);
                check("POINT_CLOUD_FRAME_DOES_NOT_REFIT", checkFixedView() && instances->count() == 2
                    && (instances->instancePosition(1) - expected(32 * 48 - 1)).length() < .001f);
                view->setProperty("cameraDistance", initialDistance * 1.8);
                const auto axisSnapshot = view->grabFramebuffer().convertToFormat(QImage::Format_RGB32);
                bool red=false, green=false, blue=false;
                for(int y=0; y<axisSnapshot.height(); ++y) for(int x=0; x<axisSnapshot.width(); ++x) {
                    const auto pixel = axisSnapshot.pixel(x,y);
                    red |= qRed(pixel) > qGreen(pixel)+20 && qRed(pixel) > 100;
                    green |= qGreen(pixel) > qRed(pixel)+6 && qGreen(pixel) > 70;
                    blue |= qBlue(pixel) > qRed(pixel)+30 && qBlue(pixel) > 85;
                }
                check("POINT_CLOUD_XYZ_REFERENCE_COLORS_RENDER",red&&green&&blue);
                axisSnapshot.save(path + ".point-cloud-axes.png");
                view->setProperty("cameraDistance", initialDistance);

                const auto sendPointFrame = [&](int number) {
                    sample(2, quint16(3000 + number * 20), 1);
                    frame.metadata["frame_id"] = number + 2;
                    frame.metadata["tof_sequence"] = number + 2;
                    frame.metadata["tof_timestamp_ns"] = number + 2;
                    emit session->tofFrameReady(frame);
                    return expected(2);
                };
                const auto matchesNativePoint = [&](int index, const QVector3D &position) {
                    return (instances->instancePosition(index) - position).length() < .001f;
                };
                const auto previous = expected(2);
                const auto latest = sendPointFrame(1);
                check("POINT_CLOUD_NATIVE_POINTS_REPLACE_PREVIOUS_FRAME", latest != previous
                    && instances->count() == 2 && matchesNativePoint(0, latest) && checkFixedView());
                const auto colorBefore = instances->instanceColor(0);
                initialPresentation->setColorRange(1, 3);
                check("POINT_CLOUD_NATIVE_IGNORES_DEPTH_MAP_COLOR_RANGE", instances->count() == 2
                    && matchesNativePoint(0, latest) && instances->instanceColor(0) == colorBefore);
                initialPresentation->setColorRange(.01, 3);
                colorMinimum->setValue(1.0);
                applyRange->click();
                check("POINT_CLOUD_RECOLORS_CURRENT_FRAME", instances->count() == 2
                    && matchesNativePoint(0, latest) && instances->instanceColor(0).rgb() == qRgb(0, 0, 127)
                    && instances->instanceColor(0) != colorBefore);
                colorMinimum->setValue(.01);
                applyRange->click();

                const auto zoom = [&](int delta) {
                    const QPoint center = view->rect().center();
                    QWheelEvent event(center, view->mapToGlobal(center), {}, QPoint(0, delta),
                                      Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
                    QApplication::sendEvent(view, &event);
                };
                zoom(-120);
                const bool zoomedOut = cameraDistance() > initialDistance;
                zoom(120);
                zoom(120);
                const double manualDistance = cameraDistance();
                check("POINT_CLOUD_WHEEL_ZOOMS", zoomedOut && manualDistance < initialDistance);

                auto *scene = view;
                scene->setProperty("orbitYaw", 42);
                sendPointFrame(103);
                dock->setFloating(true);
                settle(100);
                check("POINT_CLOUD_FLOAT_PRESERVES_VIEW", view->isVisible() && view
                    && view->property("orbitYaw").toInt() == 42
                    && cameraDistance() == manualDistance && instances->count() == 2);
                dock->setFloating(false);
                dock->raise();
                settle(60);
                frame.metadata["raw_age_ms"] = 975;
                emit session->tofFrameReady(frame);
                settle(55);
                check("POINT_CLOUD_EXPIRES", instances->count() == 0);
                frame.metadata["raw_age_ms"] = 0;
                emit session->tofFrameReady(frame);
                check("POINT_CLOUD_NEW_FRAME_PRESERVES_MANUAL_ZOOM", instances->count() == 2
                    && cameraDistance() == manualDistance);
                session->stop();
                check("POINT_CLOUD_CLEARS_ON_STOP", instances->count() == 0);
                emit session->tofFrameReady(frame);
                check("POINT_CLOUD_RESUME_PRESERVES_MANUAL_ZOOM", instances->count() == 2
                    && cameraDistance() == manualDistance);
                session->selectImagingScheme("board_native_tof48_high_accuracy", {});
                frame.metadata["candidate_mode"] = 25;
                emit session->tofFrameReady(frame);
                check("POINT_CLOUD_SCHEME_CHANGE_PRESERVES_MANUAL_ZOOM", instances->count() == 2
                    && cameraDistance() == manualDistance);
                frame.metadata["raw_age_ms"] = 975;
                sendPointFrame(104);
                settle(50);
                check("POINT_CLOUD_HIGH_ACCURACY_CLEARS_EXPIRED_FRAME", instances->count() == 0);
                frame.metadata["raw_age_ms"] = 0;

                const int meshCell = 15 * 48 + 4;
                const auto nativePatch = [&](double zMm) {
                    for (int i : {meshCell, meshCell + 1, meshCell + 2,
                                  meshCell + 48, meshCell + 49, meshCell + 50}) {
                        const double target = zMm + ((i - meshCell) % 48 == 2 ? 800. : 0.);
                        const auto range = (target - 1000. * cal.translation[2]) / cal.cameraRays[i][2];
                        sample(i, quint16(qRound(range * 4.)), 1);
                    }
                };
                frame.samples.fill(0);
                nativePatch(800.);
                emit session->tofFrameReady(frame);
                auto *sceneRoot = view;
                const auto formerTarget = sceneRoot->property("cameraTarget");
                const auto patchCenter = (expected(meshCell) + expected(meshCell + 49)) * .5f;
                sceneRoot->setProperty("cameraTarget", patchCenter);
                const auto zColor = PointCloudColorScale::color(-expected(meshCell).z() / 1000.);
                const QRgb nativeJet = instances->instanceColor(0).rgb();
                check("POINT_CLOUD_NATIVE_POINTS_RENDER_JET", nativeJet == zColor
                    && framebufferHasColor(nativeJet));
                displayMode->setCurrentIndex(1);
                check("POINT_CLOUD_HIGH_ACCURACY_MESH_USES_PROJECTED_Z_AND_BREAKS_AT_STEP", meshVisible()
                    && triangleCount() == 2 && instances->count() == 0
                    && (meshPosition(0) - expected(meshCell)).length() < .001f && cameraDistance() == manualDistance);
                check("POINT_CLOUD_NATIVE_MESH_MATCHES_POINTS_JET", meshColor(0) == nativeJet
                    && framebufferHasColor(nativeJet));
                // The framebuffer readback can outlast the simulated measurement's freshness window.
                emit session->tofFrameReady(frame);
                colorMode->setCurrentIndex(1);
                const QRgb dynamicNativeMesh = meshColor(0);
                displayMode->setCurrentIndex(0);
                check("POINT_CLOUD_DYNAMIC_NATIVE_POINTS_AND_MESH_USE_SAME_CAMERA_Z",
                    dynamicNativeMesh != nativeJet && dynamicNativeMesh == instances->instanceColor(0).rgb()
                    && matchesNativePoint(0, expected(meshCell)) && !colorMinimum->isVisible());
                displayMode->setCurrentIndex(1);
                colorMode->setCurrentIndex(0);
                sceneRoot->setProperty("cameraTarget", formerTarget);
                session->selectImagingScheme("board_native_tof48", {});
                frame.metadata["candidate_mode"] = 24;
                sample(meshCell, 0, 0);
                emit session->tofFrameReady(frame);
                check("POINT_CLOUD_NATIVE_MESH_LEAVES_HOLES", displayMode->isEnabled() && meshVisible()
                    && triangleCount() == 1 && (meshPosition(0) - expected(meshCell + 1)).length() < .001f);
                nativePatch(850.);
                frame.metadata["tof_sequence"] = 300;
                emit session->tofFrameReady(frame);
                check("POINT_CLOUD_NATIVE_MESH_REPLACES_PREVIOUS_FRAME", triangleCount() == 2
                    && std::abs(meshPosition(0).z() + 850.f) <= .13f);
                dock->setFloating(true);
                settle(100);
                check("POINT_CLOUD_FLOAT_PRESERVES_CURRENT_MESH", view->isVisible()
                    && meshVisible() && triangleCount() == 2 && cameraDistance() == manualDistance);
                dock->setFloating(false);
                dock->raise();
                displayMode->setCurrentIndex(0);
                check("POINT_CLOUD_MESH_SWITCH_SHOWS_CURRENT_POINTS", !meshVisible()
                    && triangleCount() == 0 && instances->count() == 6);
                pause->click();
                emit session->tofFrameReady(frame);
                settle(130);
                check("POINT_CLOUD_STOP_CLEARS_NATIVE_FRAME", pause->isChecked() && view->isHidden()
                    && instances->count() == 0 && triangleCount() == 0);
                pause->click();
                const bool waitingForTof = instances->count() == 0;
                frame.metadata["tof_sequence"] = 301;
                emit session->tofFrameReady(frame);
                settle(130);
                check("POINT_CLOUD_RESUME_NATIVE_USES_FRESH_FRAMES", waitingForTof && !pause->isChecked()
                    && view->isVisible() && instances->count() == 6 && cameraDistance() == manualDistance);
                session->selectImagingScheme(visibleHostScheme, {});
                auto *zero = window.depth()->findChild<QPushButton *>("tofOffsetReset");
                if (zero) zero->click(); // The synthetic geometry below uses the unshifted grid.
                check("FACTORY_TOF_ALIGNMENT_CAN_BE_ZEROED", zero && !zero->isEnabled() && session->tofProjectionOffset().isNull());
                emit session->tofFrameReady(frame);
                check("POINT_CLOUD_IGNORES_PREVIOUS_GRID", instances->count() == 0);
                auto *resolution = dock->findChild<QComboBox *>("rvPointCloudResolution");
                check("HOST_CLOUD_DEFAULTS_TO_SMOOTH", resolution && resolution->isVisible() && resolution->currentData().toInt() == 4);
                if (resolution) resolution->setCurrentIndex(1);

                const auto &profile = RvCameraView::outputProfile(visibleHostModel);
                const int pixels = profile.outputWidth * profile.outputHeight;
                QByteArray depth(profile.depthBytes(), 0);
                const auto setDepth = [&](int x, int y, float z) {
                    quint32 bits;
                    std::memcpy(&bits, &z, sizeof(bits));
                    qToLittleEndian(bits, depth.data() + (y * profile.outputWidth + x) * sizeof(bits));
                };
                const QJsonObject metadata{{"assist_host_model", visibleHostModel}, {"depth_unit", "camera-Z_m_float32"},
                    {"width", 480}, {"height", 640}, {"assist_output_grid", RvCameraView::DepthPro2Grid}, {"depth_stride", profile.outputWidth*4}, {"depth_K", RvCameraView::intrinsics(profile)},
                    {"rectify_map_sha256", profile.mapSha}, {"assist_output_restored_to_calibrated_grid", true},
                    {"assist_fusion", QJsonObject{{"fusion_mode", "global_scale"}, {"dtof_corrected", true}}}};
                const auto count = [&] { return depthInstances->count(); };
                const auto waitForCount = [&](int expectedCount) {
                    QElapsedTimer timer;
                    timer.start();
                    while (count() != expectedCount && timer.elapsed() < 2000)
                        settle(10);
                    return count() == expectedCount;
                };
                setDepth(4, 2, .75f);
                setDepth(5, 2, std::numeric_limits<float>::quiet_NaN());
                setDepth(6, 2, -1.f);
                setDepth(7, 2, std::numeric_limits<float>::infinity());
                setDepth(476, 638, 1.75f);
                auto invalidDepth = metadata;
                invalidDepth["assist_output_restored_to_calibrated_grid"] = false;
                emit session->assistDepthSnapshotReady(depth, invalidDepth, {});
                invalidDepth = metadata;
                invalidDepth["width"] = 640;
                invalidDepth["height"] = 480;
                emit session->assistDepthSnapshotReady(depth, invalidDepth, {});
                invalidDepth = metadata;
                invalidDepth["depth_K"] = QJsonArray{100, 100, 100, 100};
                emit session->assistDepthSnapshotReady(depth, invalidDepth, {});
                emit session->assistDepthSnapshotReady(depth.chopped(4), metadata, {});
                settle(45);
                check("POINT_CLOUD_REJECTS_WRONG_DEPTH_GEOMETRY", count() == 0);
                emit session->assistDepthSnapshotReady(depth, metadata, {});
                const bool hasSparseDepth = waitForCount(2);
                const auto matchesDepth = [&](const QVector3D &point, int x, int y, float metres) {
                    const float z = metres * 1000.f;
                    return std::abs(point.x() - (x - profile.cx()) * z / profile.focal) < .001
                        && std::abs(point.y() - (profile.cy() - y) * z / profile.focal) < .001
                        && point.z() == -z;
                };
                check("POINT_CLOUD_ASSISTED_CAMERA_Z_XYZ_SKIPS_INVALID", hasSparseDepth
                    && matchesDepth(depthInstances->instancePosition(0), 4, 2, .75f)
                    && matchesDepth(depthInstances->instancePosition(1), 476, 638, 1.75f));
                const QRgb originalColor = qRgb(0, 124, 255);
                check("POINT_CLOUD_ASSISTED_COLORS_BY_CAMERA_Z", hasSparseDepth
                    && depthInstances->instanceColor(0).rgb() == originalColor);

                initialPresentation->setColorRange(.1, 5.0);
                settle(45);
                check("POINT_CLOUD_ASSISTED_IGNORES_DEPTH_MAP_COLOR_RANGE", colorMinimum->value() == .01
                    && colorMaximum->value() == 3.0 && depthInstances->instanceColor(0).rgb() == originalColor);
                colorMinimum->setValue(4.0);
                check("POINT_CLOUD_REJECTS_INVERTED_COLOR_RANGE", !applyRange->isEnabled());
                colorMinimum->setValue(.2);
                auto *rangeInput = colorMaximum->findChild<QLineEdit *>();
                if (rangeInput) {
                    colorMaximum->setFocus();
                    rangeInput->selectAll();
                    QKeyEvent erase(QEvent::KeyPress, Qt::Key_Backspace, Qt::NoModifier);
                    QApplication::sendEvent(rangeInput, &erase);
                    QKeyEvent two(QEvent::KeyPress, Qt::Key_2, Qt::NoModifier, QStringLiteral("2"));
                    QApplication::sendEvent(rangeInput, &two);
                }
                check("POINT_CLOUD_APPLY_AVAILABLE_AFTER_TYPING_COLOR_LIMIT", rangeInput
                    && applyRange->isEnabled() && colorMaximum->value() == 2.0);
                const QVector3D nearPosition = depthInstances->instancePosition(0);
                applyRange->click();
                const QRgb recolored = qRgb(0, 184, 255);
                QElapsedTimer colorWait;
                colorWait.start();
                while (depthInstances->instanceColor(0).rgb() != recolored && colorWait.elapsed() < 2000)
                    settle(10);
                check("POINT_CLOUD_ASSISTED_RECOLORS_WITHOUT_CHANGING_POINTS", count() == 2 && recolored != originalColor
                    && depthInstances->instanceColor(0).rgb() == recolored && depthInstances->instancePosition(0) == nearPosition
                    && initialPresentation->colorMinimum() == .1 && initialPresentation->colorMaximum() == 5.0);
                const double viewDistance = cameraDistance();
                diameter->setValue(4.2);
                const QSettings pointPreferences;
                check("POINT_CLOUD_ASSISTED_DISPLAY_PREFERENCES", view->property("depthPointDiameter").toDouble() == 4.2
                    && cameraDistance() == viewDistance && depthInstances->instancePosition(0) == nearPosition
                    && pointPreferences.value("pointCloud/assistedPointDiameterPx").toDouble() == 4.2
                    && pointPreferences.value("pointCloud/assistedColorMinimumM").toDouble() == .2
                    && pointPreferences.value("pointCloud/assistedColorMaximumM").toDouble() == 2.0);
                initialPresentation->setColorRange(.01, 3.0);

                const auto waitForPointColor = [&](QRgb expected) {
                    QElapsedTimer timer;
                    timer.start();
                    while ((count() != 2 || depthInstances->instanceColor(0).rgb() != expected) && timer.elapsed() < 2000)
                        settle(10);
                    return count() == 2 && depthInstances->instanceColor(0).rgb() == expected;
                };
                colorMode->setCurrentIndex(1);
                const QRgb equalized = PointCloudColorScale::jet(std::pow(.5, .65));
                check("POINT_CLOUD_DYNAMIC_ASSISTED_RECOLORS_LATEST_AND_PERSISTS",
                    waitForPointColor(equalized) && depthInstances->instancePosition(0) == nearPosition
                    && !colorMinimum->isVisible() && !applyRange->isVisible()
                    && QSettings().value("pointCloud/colorMode").toString() == "dynamic");
                {
                    RvPointCloudWidget restored(session);
                    const auto *restoredMode = restored.findChild<QComboBox *>("rvPointCloudColorMode");
                    check("POINT_CLOUD_DYNAMIC_RESTORES_SAVED_MODE", restoredMode && restoredMode->currentIndex() == 1);
                }
                setDepth(476, 638, .6f);
                emit session->assistDepthSnapshotReady(depth, metadata, {});
                check("POINT_CLOUD_DYNAMIC_COLOR_FOLLOWS_FRAME_HISTOGRAM",
                    waitForPointColor(qRgb(127, 0, 0)) && depthInstances->instancePosition(0) == nearPosition);
                emit session->assistDepthSnapshotReady(depth, metadata, {});
                colorMode->setCurrentIndex(0);
                check("POINT_CLOUD_DYNAMIC_SWITCH_BACK_KEEPS_FIXED_Z_RANGE",
                    waitForPointColor(recolored) && colorMinimum->isVisible() && colorMinimum->value() == .2
                    && colorMaximum->value() == 2.0 && !applyRange->isEnabled());

                depth.fill(0);
                for (int y = 150; y < 330; y += 6)
                    for (int x = 220; x < 420; x += 6)
                        setDepth(x, y, .8f);
                emit session->assistDepthSnapshotReady(depth, metadata, {});
                const bool hasDiscFrame = waitForCount(30 * 34);
                const auto coloredPixels = [&] {
                    settle(25);
                    const auto image = view->grabFramebuffer().convertToFormat(QImage::Format_RGB32);
                    int colored = 0;
                    for (int y = 0; y < image.height(); ++y) {
                        const auto *line = reinterpret_cast<const QRgb *>(image.constScanLine(y));
                        for (int x = 0; x < image.width(); ++x) {
                            const QRgb rgb = line[x];
                            colored += std::max({qRed(rgb), qGreen(rgb), qBlue(rgb)})
                                - std::min({qRed(rgb), qGreen(rgb), qBlue(rgb)}) > 125;
                        }
                    }
                    return colored;
                };
                diameter->setValue(2.4);
                const int defaultCoverage = coloredPixels();
                diameter->setValue(4.2);
                check("POINT_CLOUD_ASSISTED_DIAMETER_CHANGES_SCREEN_COVERAGE", hasDiscFrame
                    && defaultCoverage > 100 && coloredPixels() > defaultCoverage);

                depth.fill(0);
                for (int y : {150, 151}) {
                    setDepth(220, y, .8f);
                    setDepth(221, y, .8f);
                    setDepth(222, y, 1.6f);
                }
                setDepth(220, 150, std::numeric_limits<float>::quiet_NaN());
                displayMode->setCurrentIndex(1);
                emit session->assistDepthSnapshotReady(depth, metadata, {});
                check("POINT_CLOUD_ASSISTED_MESH_PRESERVES_CAMERA_Z_AND_LEAVES_GAPS", waitForTriangles(1)
                    && meshVisible() && count() == 0 && !diameter->isEnabled()
                    && matchesDepth(meshPosition(0), 221, 150, .8f)
                    && meshColor(0) == PointCloudColorScale::color(.8f, .2, 2.0));

                // Use a wide enough transition that each local Z step used to pass the mesh limit.
                constexpr int surfaceWidth = 20, transitionWidth = 11, surfaceHeight = 28;
                constexpr int surfaceStartX = 220, surfaceStartY = 150;
                const auto putSurface = [&](int column, int row, float z, bool transpose) {
                    setDepth(surfaceStartX + (transpose ? row : column),
                             surfaceStartY + (transpose ? column : row), z);
                };
                const qsizetype surfaceTriangles = 4 * (surfaceWidth - 1) * (surfaceHeight - 1);
                const int surfacePoints = 2 * surfaceWidth * surfaceHeight;
                for (const bool transpose : {false, true}) {
                    depth.fill(0);
                    for (int row = 0; row < surfaceHeight; ++row) {
                        for (int x = 0; x < surfaceWidth; ++x) {
                            putSurface(x, row, .8f, transpose);
                            putSurface(x + surfaceWidth + transitionWidth, row, 1.22f, transpose);
                        }
                        for (int x = 0; x < transitionWidth; ++x)
                            putSurface(surfaceWidth + x, row, .8f + .035f * (x + 1), transpose);
                    }
                    displayMode->setCurrentIndex(1);
                    emit session->assistDepthSnapshotReady(depth, metadata, {});
                    check(transpose ? "POINT_CLOUD_MESH_CUTS_VERTICAL_DEPTH_TRANSITION"
                                    : "POINT_CLOUD_MESH_CUTS_HORIZONTAL_DEPTH_TRANSITION",
                        waitForTriangles(surfaceTriangles) && mesh->vertexData().size() == surfacePoints * mesh->stride());
                    displayMode->setCurrentIndex(0);
                    check(transpose ? "POINT_CLOUD_POINTS_SKIP_VERTICAL_DEPTH_TRANSITION"
                                    : "POINT_CLOUD_POINTS_SKIP_HORIZONTAL_DEPTH_TRANSITION",
                        waitForCount(surfacePoints) && depthInstances->instancePosition(0).z() == -800.f
                        && depthInstances->instancePosition(surfacePoints - 1).z() == -1220.f);
                }

                depth.fill(0);
                for (int row = 0; row < 36; ++row)
                    for (int x = 0; x < 48; ++x)
                        putSurface(x, row, 1.f / (1.34f - .012f * x), false);
                emit session->assistDepthSnapshotReady(depth, metadata, {});
                check("POINT_CLOUD_POINTS_KEEP_SLANTED_PLANE", waitForCount(48 * 36));

                depth.fill(0);
                for (int row = 0; row < 36; ++row)
                    for (int x = 0; x < 41; ++x)
                        putSurface(x, row, x == 20 ? .55f : 1.4f, false);
                emit session->assistDepthSnapshotReady(depth, metadata, {});
                check("POINT_CLOUD_POINTS_KEEP_THIN_FOREGROUND", waitForCount(41 * 36)
                    && depthInstances->instancePosition(20).z() == -550.f);

                for (int y = 0; y < profile.outputHeight; ++y)
                    for (int x = 0; x < profile.outputWidth; ++x)
                        setDepth(x, y, 1.f);
                if (resolution) resolution->setCurrentIndex(0);
                emit session->assistDepthSnapshotReady(depth, metadata, {});
                check("SMOOTH_CLOUD_RETAINS_FULL_GRID_INTRINSICS", waitForCount(120*160)
                    && matchesDepth(depthInstances->instancePosition(120*80+60), 240, 320, 1.f)
                    && matchesDepth(depthInstances->instancePosition(120*160-1), 476, 636, 1.f));
                displayMode->setCurrentIndex(1);
                const int smoothTriangles = 2*119*159;
                check("SMOOTH_MESH_SAMPLES_CORRECTED_DEPTH", waitForTriangles(smoothTriangles) && meshPosition(0).z() == -1000.f);
                setDepth(2, 2, 0.f);
                emit session->assistDepthSnapshotReady(depth, metadata, {});
                check("SMOOTH_MESH_PRESERVES_INTERIOR_HOLE", waitForTriangles(smoothTriangles-2));
                setDepth(2, 2, 1.f);
                if (resolution) resolution->setCurrentIndex(1);
                displayMode->setCurrentIndex(1);
                emit session->assistDepthSnapshotReady(depth, metadata, {});
                const qsizetype fullMeshTriangles = 2 * (profile.outputWidth - 1) * (profile.outputHeight - 1);
                const bool hasFullMesh = waitForTriangles(fullMeshTriangles);
                check("POINT_CLOUD_ASSISTED_MESH_RENDERS_ALL_GRID_CELLS", hasFullMesh && meshVisible()
                    && mesh->vertexData().size() == pixels * mesh->stride() && coloredPixels() > 1000);
                const QRgb meshJet = meshColor(0);
                check("POINT_CLOUD_ASSISTED_MESH_RENDERS_JET", meshJet == qRgb(70, 255, 184)
                    && framebufferHasColor(meshJet));

                displayMode->setCurrentIndex(0);
                displayMode->setCurrentIndex(1);
                displayMode->setCurrentIndex(0);
                const auto fullResolutionStatus = pointCloudText("%1×%2 %3 · %4 / %5 points")
                    .arg(profile.outputWidth).arg(profile.outputHeight).arg(pointCloudText("assisted depth"))
                    .arg(pixels).arg(pixels);
                check("POINT_CLOUD_ASSISTED_FULL_RESOLUTION", waitForCount(pixels) && instances->count() == 0
                    && triangleCount() == 0 && !meshVisible() && diameter->isEnabled()
                    && status && status->text() == fullResolutionStatus);
                check("POINT_CLOUD_ASSISTED_POINTS_MATCH_MESH_JET", depthInstances->instanceColor(0).rgb() == meshJet
                    && framebufferHasColor(meshJet));
                colorMode->setCurrentIndex(1);
                displayMode->setCurrentIndex(1);
                check("POINT_CLOUD_DYNAMIC_ASSISTED_MESH_RECOLORS_WITHOUT_CHANGING_TRIANGLES",
                    waitForTriangles(fullMeshTriangles) && meshVisible() && meshColor(0) == qRgb(127, 0, 0)
                    && meshPosition(0).z() == -1000.f);
                colorMode->setCurrentIndex(0);
                displayMode->setCurrentIndex(0);
                waitForCount(pixels);

                auto pairedMetadata=metadata;
                pairedMetadata["frame_id"]=123;
                pairedMetadata["assist_diagnostic_payload"]="mono_reasons_v1";
                QByteArray mono(profile.depthBytes()+2*RvDepthDiagnostic::ReasonBytes,0);
                for(int i=0;i<pixels;++i)qToLittleEndian<quint32>(0x3f000000,mono.data()+i*4);
                auto *monoButton=window.depth()->findChild<QPushButton *>("depthMonocularOnly");
                auto *assistCanvas=static_cast<RvDepthView *>(window.depth()->findChild<QWidget *>("rvAssistDepthCanvas"));
                emit session->assistDepthSnapshotReady(depth,pairedMetadata,{},RvTofFrame{},mono);
                settle(45);
                const auto correctedImage=window.depth()->snapshot().depthImage;
                if(monoButton)monoButton->click();
                const auto waitForZ=[&](float z) {
                    QElapsedTimer timer;timer.start();
                    while((count()!=pixels||depthInstances->instancePosition(0).z()!=z)&&timer.elapsed()<2500)
                        settle(10);
                    return count()==pixels&&depthInstances->instancePosition(0).z()==z;
                };
                check("MONOCULAR_SWITCH_AFFECTS_DEPTH_VIEW_AND_CLOUD_SAME_FRAME",monoButton&&monoButton->isChecked()
                    &&waitForZ(-500)&&assistCanvas&&assistCanvas->property("frameId").toInt()==123
                    &&!correctedImage.isNull()&&assistCanvas->colorAt(0,0)!=correctedImage.pixel(0,0)
                    &&status&&status->text().contains(pointCloudText("monocular depth")));
                check("MONOCULAR_PREVIEW_SAVES_CORRECTED_METRES_AND_IMAGE",
                    window.depth()->snapshot().metresFloat32LE==depth&&window.depth()->snapshot().depthImage==correctedImage);
                displayMode->setCurrentIndex(1);
                check("MONOCULAR_MESH_USES_SAME_UNADJUSTED_Z",waitForTriangles(fullMeshTriangles)&&meshPosition(0).z()==-500.f);
                if(monoButton)monoButton->click();
                displayMode->setCurrentIndex(0);
                check("MONOCULAR_SWITCH_RESTORES_SAME_CORRECTED_FRAME",monoButton&&!monoButton->isChecked()
                    &&waitForZ(-1000)&&assistCanvas&&assistCanvas->colorAt(0,0)==correctedImage.pixel(0,0));

                auto *right = window.depth()->findChild<QToolButton *>("tofOffsetRight");
                auto *down = window.depth()->findChild<QToolButton *>("tofOffsetDown");
                const int savedRotation = window.depth()->displayRotationDegrees();
                window.depth()->setDisplayRotationDegrees(90);
                session->setMonocularDisplay(true);
                if (right) right->click();
                if (down) down->click();
                check("TOF_ARROWS_FOLLOW_SCREEN_ROTATION_AND_INVALIDATE_OLD_CLOUD",
                    right && down && zero && zero->isEnabled() && session->tofProjectionOffset() == QPoint(1,-1)
                    && !session->monocularDisplay() && count() == 0 && triangleCount() == 0
                    && window.depth()->snapshot().metresFloat32LE.isEmpty());
                window.depth()->setDisplayRotationDegrees(savedRotation);

                const bool wasStopped = session->m_userStopped;
                session->m_userStopped = false; // Simulate the active stream supplying these frames.
                auto awaiting = pairedMetadata;
                awaiting[RvAssistFusion::ProjectionOffsetField] = QJsonArray{1, -1};
                awaiting["assist_fusion"] = QJsonObject{{"fusion_mode", "monocular"}, {"dtof_corrected", false}};
                emit session->assistDepthSnapshotReady(mono.left(profile.depthBytes()), awaiting, {}, {}, mono);
                settle(40);
                check("CORRECTED_CLOUD_WAITS_FOR_TOF_REFERENCE", count() == 0 && triangleCount() == 0
                    && status && status->text() == pointCloudText("Waiting for ToF-corrected depth..."));
                session->setMonocularDisplay(true);
                check("EXPLICIT_MONOCULAR_PREVIEW_STILL_AVAILABLE_WITHOUT_TOF", waitForZ(-500));
                session->setMonocularDisplay(false);
                auto supported = awaiting;
                supported["assist_fusion"] = QJsonObject{{"fusion_mode", "held_scale"}, {"dtof_corrected", false},
                                                         {"scale_reference_frame_id", 122}, {"scale", 2.0}};
                emit session->assistDepthSnapshotReady(depth, supported, {}, {}, mono);
                check("POINT_CLOUD_USES_TOF_SCALED_METRES_FOR_OFFSET", waitForZ(-1000)
                    && window.depth()->snapshot().metresFloat32LE == depth);
                displayMode->setCurrentIndex(1);
                check("POINT_CLOUD_MESH_USES_TOF_SCALED_METRES_FOR_OFFSET", waitForTriangles(fullMeshTriangles)
                    && meshPosition(0).z() == -1000.f);
                const QString previousCloudStatus = status ? status->text() : QString();
                if (zero) zero->click();
                check("RESET_TOF_OFFSET_KEEPS_COMPLETE_MESH_UNTIL_REPLACEMENT", zero && !zero->isEnabled()
                    && session->tofProjectionOffset().isNull() && triangleCount() == fullMeshTriangles
                    && status && status->text() == previousCloudStatus
                    && window.depth()->snapshot().metresFloat32LE.isEmpty());
                emit session->assistDepthStreamCleared(QStringLiteral("expired"));
                check("PENDING_OFFSET_STILL_EXPIRES_WITHOUT_NEW_INPUT", triangleCount() == 0 && count() == 0);
                session->m_userStopped = wasStopped;
                displayMode->setCurrentIndex(0);
                emit session->assistDepthSnapshotReady(depth, pairedMetadata, {}, {}, mono);

                check("NO_RETIRED_SPLIT_CORRECTION_CONTROL", !window.depth()->findChild<QPushButton *>("depthSplitCorrection"));

                dock->setFloating(true);
                settle(100);
                check("POINT_CLOUD_ASSISTED_FLOAT_PRESERVES_GEOMETRY_AND_ZOOM", waitForCount(pixels)
                    && cameraDistance() == manualDistance && view->property("orbitYaw").toInt() == 42
                    && view->property("depthPointDiameter").toDouble() == 4.2);
                dock->setFloating(false);
                dock->raise();
                settle(60);
                if (reset)
                    reset->click();
                check("POINT_CLOUD_RESET_VIEW", view
                    && view->property("orbitYaw").toInt() == -25 && checkFixedView()
                    && diameter->value() == 4.2 && colorMaximum->value() == 2.0);

                displayMode->setCurrentIndex(1);
                const bool meshBeforeClear = waitForTriangles(fullMeshTriangles);
                emit session->assistDepthSnapshotReady(depth, metadata, {});
                emit session->assistDepthStreamCleared("Expired");
                settle(75);
                check("POINT_CLOUD_ASSISTED_CLEAR_INVALIDATES_CONVERSION", meshBeforeClear && count() == 0
                    && triangleCount() == 0 && !meshVisible());

                emit session->assistDepthSnapshotReady(depth, metadata, {});
                const bool runningMesh = waitForTriangles(fullMeshTriangles);
                QByteArray newerDepth(profile.depthBytes(), Qt::Uninitialized);
                for (int i = 0; i < pixels; ++i)
                    qToLittleEndian<quint32>(0x3f400000, newerDepth.data() + i * 4);
                emit session->assistDepthSnapshotReady(depth, metadata, {});
                emit session->assistDepthSnapshotReady(newerDepth, metadata, {});
                const bool captureWasStopped = session->userStopped();
                const double resumeDistance = cameraDistance();
                pause->click();
                const bool stoppedCloud = pause->isChecked() && view->isHidden() && status
                    && status->text() == pointCloudText("Point cloud stopped")
                    && pause->text() == pointCloudText("Resume point cloud");
                auto pausedMetadata = metadata;
                pausedMetadata["frame_id"] = 126;
                emit session->assistDepthSnapshotReady(newerDepth, pausedMetadata, {});
                QImage video(64, 36, QImage::Format_RGB32);
                video.fill(Qt::yellow);
                emit session->cameraFrameReady(video);
                dock->hide();
                dock->show();
                dock->raise();
                settle(150);
                const auto *cameraPage = window.findChild<RtspCameraPage *>();
                check("POINT_CLOUD_STOP_DISCARDS_ASSISTED_WORK", runningMesh && stoppedCloud
                    && pause->isChecked() && view->isHidden() && count() == 0 && triangleCount() == 0 && !meshVisible());
                check("POINT_CLOUD_STOP_KEEPS_SHARED_DEPTH_AND_VIDEO", assistCanvas && cameraPage
                    && assistCanvas->property("frameId").toInt() == 126 && window.depth()->snapshot().metresFloat32LE == newerDepth
                    && cameraPage->currentFrameImage() == video && session->currentImagingScheme() == visibleHostScheme
                    && session->userStopped() == captureWasStopped);
                pause->click();
                settle(150);
                check("POINT_CLOUD_RESUME_ASSISTED_WAITS_FOR_FRESH_FRAME", !pause->isChecked() && view->isVisible()
                    && triangleCount() == 0 && count() == 0 && cameraDistance() == resumeDistance);
                displayMode->setCurrentIndex(0);
                emit session->assistDepthSnapshotReady(depth, metadata, {});
                const bool converted = waitForCount(pixels);
                check("POINT_CLOUD_RESUME_ASSISTED_PROJECTS_NEW_FRAME", converted
                    && depthInstances->instancePosition(0).z() == -1000.f);
                session->selectImagingScheme("board_native_tof48", {});
                emit session->assistDepthSnapshotReady(depth, metadata, {});
                settle(75);
                check("POINT_CLOUD_NATIVE_MODE_CLEARS_AND_IGNORES_ASSISTED_DEPTH", converted && waitForCount(0));
                check("POINT_CLOUD_SCHEME_SWITCH_KEEPS_SHARED_JET_RANGE", colorMinimum->isVisible()
                    && colorMinimum->value() == .2 && colorMaximum->value() == 2.0 && !applyRange->isEnabled());
                session->selectImagingScheme(visibleHostScheme, {});
                emit session->streamCleared();
            }
            window.resetLayout();
        }
    }
    for(const auto* retired:{"board_litesr_near_384x256_host_contour_hd","board_litesr_near_384x256_high_accuracy_host_contour_hd","board_litesr_near_full_host_contour_hd","board_litesr_near_128x128_depth_only","board_litesr_384x256_contour_relative","board_tiny_nv12_128x80","unknown"}){
        check(QString("RETIRED_SCHEME_ABSENT_")+retired,models->findData(retired)==-1);
        session->selectImagingScheme(retired,{});
        check(QString("RETIRED_SCHEME_API_REJECTED_")+retired,session->currentImagingScheme()==visibleHostScheme&&session->userStopped());
        QSettings().setValue("depth/imagingScheme",retired);
        QSettings().setValue("depth/boardLiteSrHostHoleMode",2);
        RvSessionController reopened;
        check(QString("RETIRED_SCHEME_MIGRATES_TO_G_")+retired,restoredHostPreference(reopened)&&reopened.userStopped()&&reopened.dtofCandidateMode()==RvDtofCandidates::Native48&&!QSettings().contains("depth/boardLiteSrHostHoleMode"));
    }
    for(const auto &migration : {
            std::pair{"board_native_tof48", RvSessionController::Native48ExtendedIntegrationScheme},
            std::pair{"board_native_tof48_high_accuracy", RvSessionController::Native48HighAccuracy1200KScheme}}) {
        QSettings().setValue("depth/imagingScheme", migration.first);
        RvSessionController migrated;
        check(QString("OLD_BOARD_SCHEME_MIGRATES_TO_1200K_")+migration.first,
            migrated.currentImagingScheme()==migration.second&&migrated.native48ExtendedIntegration()
            &&QSettings().value("depth/imagingScheme").toString()==migration.second);
    }
    for(const auto *scheme:{RvSessionController::Native48ExtendedIntegrationScheme,
                            RvSessionController::Native48HighAccuracy1200KScheme}){
        const QString schemeId=QLatin1String(scheme);
        const int expectedMode=schemeId.contains("high_accuracy")?RvDtofCandidates::Native48HighAccuracy:RvDtofCandidates::Native48;
        session->selectImagingScheme(scheme,{});
        check(QString("NATIVE_MODE_SELECTS_WHILE_STOPPED_")+scheme,session->userStopped()&&!session->busy()&&!session->assistDepthEnabled()
            &&session->currentImagingScheme()==scheme&&models->currentData()==scheme
            &&session->dtofCandidateMode()==expectedMode&&session->native48ExtendedIntegration()
            &&window.depth()->selectedWidth()==48&&window.depth()->selectedHeight()==32);
        RvSessionController reopened;
        check(QString("NATIVE_MODE_PERSISTS_")+scheme,reopened.currentImagingScheme()==scheme&&!reopened.assistDepthEnabled()&&reopened.userStopped()
            &&reopened.dtofCandidateMode()==expectedMode&&reopened.native48ExtendedIntegration());
        const auto *sdk=session->depthSdk();
        check(QString("NATIVE_MODE_CONFIGURES_SDK_WHILE_STOPPED_")+scheme,
            sdk&&sdk->available()&&sdk->currentImagingScheme()==RvDtofCandidates::name(expectedMode)
            &&sdk->userStopped());
    }
    session->selectImagingScheme(visibleHostScheme,{});
    check("NO_BOARD_DEPTH_OR_REPAIR_UI",!window.depth()->findChild<QWidget*>("rvDtofFastDepthCanvas")&&!window.depth()->findChild<QWidget*>("rvLiteSrRepairSettings")&&!window.depth()->findChild<QWidget*>("rvBoardLiteSrHostContour"));
    auto *depthStart=window.findChild<QPushButton *>("rvDepthStart");
    auto *depthStop=window.findChild<QPushButton *>("rvDepthStop");
    auto *depthReconnect=window.findChild<QPushButton *>("rvDepthReconnect");
    auto *cameraStart=window.findChild<QPushButton *>("rtspCameraStart");
    auto *cameraStop=window.findChild<QPushButton *>("rtspCameraStop");
    auto *cameraReconnect=window.findChild<QPushButton *>("rtspCameraReconnect");
    const bool controlsPresent=depthStart&&depthStop&&depthReconnect&&cameraStart&&cameraStop&&cameraReconnect;
    check("SHARED_CONTROLS_IDLE",controlsPresent&&depthStart->isEnabled()&&cameraStart->isEnabled()
        &&!depthStop->isEnabled()&&!cameraStop->isEnabled()&&depthReconnect->isEnabled()&&cameraReconnect->isEnabled());
    if(controlsPresent){
        session->selectImagingScheme(visibleHostScheme,{});
        if(qEnvironmentVariable("RV_TEST_OFFLINE_ONLY")=="1"){
            const auto remainsIdle=[&] {
                return session->userStopped()&&!session->busy()&&session->depthSdk()->userStopped()
                    &&depthStart->isEnabled()&&cameraStart->isEnabled()
                    &&!depthStop->isEnabled()&&!cameraStop->isEnabled();
            };
            depthStart->click();
            check("DEPTH_START_STAYS_OFFLINE",remainsIdle());
            cameraReconnect->click();
            check("CAMERA_RECONNECT_STAYS_OFFLINE",remainsIdle());
            session->startAutomatically();
            session->startAutomatically(true);
            settle(50);
            check("AUTOMATIC_START_BLOCKED_OFFLINE",session->userStopped()&&!session->busy());
            check("USB_AUTOMATIC_CHECK_BLOCKED_OFFLINE",!session->automaticStartAllowed(session->deviceProfile().id));
            const auto stopRevision=session->stopRevision();session->stop();
            check("USB_PENDING_CHECK_REVOKED_BY_STOP",session->stopRevision()>stopRevision);

            using Stage = RvSessionController::AutomaticConnectionStage;
            auto *overlay = window.findChild<QWidget *>("rvImagingSwitchOverlay");
            auto *progress = window.findChild<QProgressBar *>("rvImagingSwitchProgress");
            auto *progressTitle = window.findChild<QLabel *>("rvImagingProgressTitle");
            auto *progressDetail = window.findChild<QLabel *>("rvImagingProgressDetail");
            check("AUTO_CONNECT_PROGRESS_HIDDEN_WHEN_IDLE",overlay && overlay->isHidden());
            if (overlay && progress && progressTitle && progressDetail) {
                const auto priorLanguage = language.language();
                language.setLanguage(LanguageManager::Language::English, false);
                session->setAutomaticConnectionStage(Stage::PreparingInference);
                check("AUTO_CONNECT_PROGRESS_WHILE_DETECTING_INFERENCE",overlay->isVisible()
                    && progress->minimum()==0 && progress->maximum()==0 && !progress->isTextVisible()
                    && progressTitle->text()=="Connecting to RV1103 automatically..."
                    && progressDetail->text()=="RV1103 detected. Checking available inference devices...");
                session->setAutomaticConnectionStage(Stage::CheckingDevice);
                check("AUTO_CONNECT_SHARED_CONTROLS",overlay->isVisible()
                    && !depthStart->isEnabled() && !cameraStart->isEnabled()
                    && !depthReconnect->isEnabled() && !cameraReconnect->isEnabled()
                    && depthStop->isEnabled() && cameraStop->isEnabled());
                const auto checkingRevision = session->stopRevision();
                cameraStop->click();
                check("AUTO_CONNECT_STOP_CANCELS_PENDING_CHECK",overlay->isHidden()
                    && session->stopRevision()>checkingRevision && session->userStopped()
                    && depthReconnect->isEnabled() && cameraReconnect->isEnabled());

                session->setAutomaticConnectionStage(Stage::StartingCapture);
                session->failPreviewControl("Offline RV1103 connection failure");
                check("AUTO_CONNECT_FAILURE_HIDES_PROGRESS",overlay->isHidden()
                    && session->userStopped() && depthReconnect->isEnabled());

                // Feed the normal host result callback without starting a worker or a board.
                session->m_userStopped = false;
                session->setAutomaticConnectionStage(Stage::WaitingForDepth);
                language.setLanguage(LanguageManager::Language::SimplifiedChinese, false);
                settle(40);
                check("AUTO_CONNECT_PROGRESS_CHINESE",overlay->isVisible()
                    && progressTitle->text()==QStringLiteral("RV1103 已连接")
                    && progressDetail->text()==QStringLiteral("正在等待首帧深度图…"));
                const auto epoch = session->presentationEpoch();
                QImage camera(32, 24, QImage::Format_RGB888);
                camera.fill(Qt::black);
                emit session->cameraFrameReady(camera);
                const auto &profile = RvCameraView::outputProfile(session->assistHostModel());
                QJsonObject metadata{{"generation", double(epoch)}, {"boot_id", "offline-rv1103"}, {"frame_id", 1},
                    {"assist_host_model", session->assistHostModel()}, {"assist_experiment", session->assistExperiment()},
                    {"assist_input_rotation_degrees", session->assistInputRotationDegrees()},
                    {"depth_K",RvCameraView::intrinsics(profile)}, {"rectify_map_sha256",profile.mapSha},
                    {"assist_output_restored_to_calibrated_grid",true},{"width", profile.outputWidth}, {"height", profile.outputHeight}, {"depth_unit", "camera-Z_m_float32"},
                    {"assist_output_grid", RvCameraView::DepthPro2Grid}, {"depth_stride", profile.outputWidth*4}};
                session->m_currentMetadata = metadata;
                QByteArray depth(profile.depthBytes(), '\0');
                qToLittleEndian<quint32>(0x3f800000, depth.data());
                emit session->m_assist->resultReady(depth, metadata, camera, epoch-1, {}, {}, camera);
                check("AUTO_CONNECT_WAITS_FOR_CURRENT_DEPTH",session->automaticConnecting() && overlay->isVisible());
                overlay->grab().save(path+".auto-connect.png");
                emit session->m_assist->resultReady(depth, metadata, camera, epoch, {}, {}, camera);
                auto *canvas = static_cast<RvDepthView *>(window.findChild<QWidget *>("rvAssistDepthCanvas"));
                QElapsedTimer renderWait;
                renderWait.start();
                while (!overlay->isHidden() && renderWait.elapsed()<900) settle(10);
                check("AUTO_CONNECT_FINISHES_AT_FIRST_RENDERABLE_DEPTH",!session->automaticConnecting() && overlay->isHidden()
                    && canvas && canvas->hasRenderableFrame() && depthReconnect->isEnabled() && cameraReconnect->isEnabled());
                session->stop();
                language.setLanguage(priorLanguage, false);
            }
        }
    }
    session->selectImagingScheme(visibleHostScheme,{});
    check("B_SCHEME_SWITCHES_ON_SAME_NATIVE48_AND_PORTRAIT_GRID",session->currentImagingScheme()==visibleHostScheme
        &&session->assistExperiment()=="B"&&session->dtofCandidateMode()==RvDtofCandidates::Native48
        &&window.depth()->selectedWidth()==480&&window.depth()->selectedHeight()==640);
    {
        RvSessionController reopened;
        check("B_SCHEME_PERSISTS",restoredHostPreference(reopened));
        constexpr qint64 rgbNs=20000000000LL;
        const QString boot="12345678-1234-1234-1234-123456789abc";
        const QString generation(32,'a');
        const auto frameAt=[&](int deltaMs,int sequence,int warnings=0){
            RvTofFrame frame;
            frame.samples=QByteArray(48*32*4,0);
            frame.metadata={{"protocol","LSG2"},{"work_mode","dtof_candidate"},{"candidate_mode",24},
                {"engine","native-hd-capture-v1"},{"model_sha256",""},{"capture_only",true},{"depth_present",false},{"photon_enabled",false},
                {"frame_id",sequence},{"tof_sequence",sequence},{"tof_timestamp_ns",rgbNs+deltaMs*1000000LL},
                {"tof_reused",false},{"generation",generation},{"boot_id",boot},
                {"dtof_width",48},{"dtof_height",32},{"dtof_bytes",frame.samples.size()},
                {"dtof_format","range_uq2_u16le_snr_u8_valid_u8"},{"dtof_range_unit","0.25_mm"},
                {"dtof_coordinate","sensor_radial_native"},{"dtof_source","tmf8829_ipc_first_peak"},
                {"dtof_fov_correction",reopened.deviceProfile().fov()},{"tof_warning_flags",warnings}};
            return frame;
        };
        const std::deque<RvTofFrame> measurements{frameAt(80,3),frameAt(10,1),frameAt(166,4),frameAt(160,5,16),frameAt(164,6,64)};
        const auto selectedSequence=[&]{
            reopened.m_dtofToken=generation;
            reopened.m_dtofReceipt={{"boot_id",boot}};
            reopened.m_hdBoardSampleNs=rgbNs+150000000;
            reopened.m_hdSampleReceivedNs=rgbNs;
            reopened.m_hdNativeFrames=measurements;
            const auto *selected=reopened.pairedHostTof(rgbNs,rgbNs);
            return selected?selected->metadata["tof_sequence"].toInt():0;
        };
        check("B_PAIRS_LATEST_ELIGIBLE_TOF_BY_CAPTURE_TIME",selectedSequence()==(HostTofWarnings::accepted(16)?5:3));
    }
    for(const auto *old:{"host_depthpro2_s_vga_fp16","host_depthpro2_s_vga_fp16_reuse_tof"}){
        QSettings().setValue("depth/imagingScheme",QLatin1String(old));
        RvSessionController reopened;
        check(QString("OLD_ASSISTED_SCHEME_MIGRATES_")+QLatin1String(old),
              restoredHostPreference(reopened));
    }
    {
        const auto model=QLatin1String(RvCameraView::UniDepthVgaNative48);
        const auto available=session->hostInferencePreflightError(uniDepthG).isEmpty();
        for(const auto &scheme : {uniDepthG,uniDepthB}) {
            const auto expectedExperiment=scheme==uniDepthG?QStringLiteral("G"):QStringLiteral("B");
            const auto item=models->model()->index(models->findData(scheme),0);
            check("UNIDEPTH_MENU_AVAILABLE_"+scheme, item.isValid()
                && item.flags().testFlag(Qt::ItemIsEnabled)==available);
            QSettings().setValue("depth/imagingScheme",scheme);
            RvSessionController reopened;
            check("UNIDEPTH_SCHEME_PERSISTS_"+scheme, QSettings().value("depth/imagingScheme")==scheme
                && reopened.currentImagingScheme()==(available?scheme:ordinaryScheme)
                && reopened.assistDepthEnabled()==available
                && (!available||(reopened.assistHostModel()==model&&reopened.assistExperiment()==expectedExperiment)));
            session->selectImagingScheme(scheme,{});
            check("UNIDEPTH_SELECTION_"+scheme, session->currentImagingScheme()==(available?scheme:visibleHostScheme)
                && (!available||(session->assistHostModel()==model&&session->assistExperiment()==expectedExperiment)));
        }
        session->selectImagingScheme(visibleHostScheme,{});
    }
#ifndef DCTS_CUSTOMER_BUILD
    // Test both selectable profiles and a clean restart with isolated test settings.
    if (qEnvironmentVariable("RV_TEST_OFFLINE_ONLY")=="1") {
        for (const auto *id:{Fusion640::DepthorLargeNearId,Fusion640::DepthorSmallNearId}) {
            const auto scheme=QString::fromLatin1(id);
            const bool available=session->hostInferencePreflightError(scheme).isEmpty();
            const auto index=models->model()->index(models->findData(scheme),0);
            check("DEPTHOR_NEAR_MENU_"+scheme,index.isValid() && index.flags().testFlag(Qt::ItemIsEnabled)==available);
            if (!available) continue;
            session->selectImagingScheme(scheme,{});
            const auto selected=[&](const RvSessionController &current){
                return current.currentImagingScheme()==scheme && current.assistHostModel()==scheme
                    && current.dtofCandidateMode()==32 && current.fusion640Selected()
                    && current.assistDepthEnabled() && current.userStopped();
            };
            check("DEPTHOR_NEAR_SELECTION_"+scheme,selected(*session));
            const auto *record=window.depth()->findChild<QPushButton *>("depthDiagnosticRecord");
            check("DEPTHOR_CLIP_IDLE_"+scheme,record && !record->isHidden() && !record->isEnabled()
                && record->text().contains("RGB"));
            const qint64 now=1000000000;
            RvSessionController::PairHealth health;
            check("DEPTHOR_SYNC_GAP_"+scheme,health.expiredReason(now,true)=="sync_gap");
            health.rgb=health.tof=now;
            for (int flags:{0,8,16,24,32,40,48,56}) {
                health.warning=flags;
                check("DEPTHOR_TOF_ALLOWED_"+scheme+QString::number(flags),health.expiredReason(now,false)=="pair_gap");
            }
            health.warning=0x40;
            check("DEPTHOR_TOF_WARNING_"+scheme,health.expiredReason(now,false)=="tof_warning");
            health.acceptedTof=now;
            check("DEPTHOR_PENDING_PAIR_"+scheme,health.expiredReason(now,false)=="pair_gap");
            health.pair=now;
            check("DEPTHOR_PENDING_RESULT_"+scheme,health.expiredReason(now,true)=="result_gap");
            RvSessionController reopened;
            check("DEPTHOR_NEAR_RESTORE_"+scheme,QSettings().value("depth/imagingScheme")==scheme && selected(reopened));
        }
        session->selectImagingScheme(visibleHostScheme,{});
    }
#endif
    for(const auto *id:{"unidepth","unidepth_wide","unidepth_wide_576","unidepth_wide_576_fp16","unidepth_wide_576_fp16_tof16","colorsr_rgb","colorsr_nv12","depthor_v3_fp32","depthor_v3_fp16","depthor_v3_int8"})
        check(QString("REMOVED_MODEL_REJECTED_")+id,!RvAssistDepth::hostModelAvailable(id)&&RuntimeDiscovery::rvAssistModelRoot(id).isEmpty());
    const auto original=session->dtofCandidateMode();
    session->selectImagingScheme("host_depthor_v3_fp32",{});
    session->selectImagingScheme("board_litesr_near_high_resolution",{});
    check("REMOVED_SCHEME_API_REJECTED",session->dtofCandidateMode()==original&&session->assistHostModel()==visibleHostModel);
    check("REMOVED_BOARD_MODE_REJECTED",!session->setDtofCandidate(15,{}));
    check("FP16_SELECTION_STOPPED",session->dtofCandidateMode()==RvDtofCandidates::Native48&&session->userStopped()&&session->assistDepthEnabled()&&session->assistExperiment()=="B");
    bool idle=true;for(auto *process:window.findChildren<QProcess *>())idle&=process->state()==QProcess::NotRunning;
    check("NO_WORKER_OR_HARDWARE_STARTED",idle);
    for(const auto *name:{"renderModeMenu","languageMenu","layoutPresetMenu"})
        check(QString("MENU_")+name,window.findChild<QMenu *>(name)!=nullptr);
    auto *rendering=RenderingSettings::instance();const auto prior=rendering->lowCostRendering();
    check("STARTUP_SMOOTH_SELECTED",prior&&window.findChild<QAction *>("actionRenderSmooth")->isChecked());
    window.findChild<QAction *>("actionRenderSmooth")->trigger();
    check("SMOOTH_RENDERING_WORKS",rendering->lowCostRendering());
    window.findChild<QAction *>("actionRenderStandard")->trigger();
    check("STANDARD_RENDERING_WORKS",!rendering->lowCostRendering());rendering->setLowCostRendering(prior);
    language.setLanguage(LanguageManager::Language::SimplifiedChinese);settle(100);
    check("CHINESE_WINDOW",window.windowTitle()==QStringLiteral("触想工作台（内测版）"));
    auto *pointCloudDock = window.findChild<QDockWidget *>("pointCloudDock");
    check("CHINESE_POINT_CLOUD_MENU", pointCloudDock && pointCloudDock->toggleViewAction()->text() == QStringLiteral("点云"));
    auto *colorMode = pointCloudDock ? pointCloudDock->findChild<QComboBox *>("rvPointCloudColorMode") : nullptr;
    check("CHINESE_POINT_CLOUD_COLOR_MODES", colorMode && colorMode->itemText(0) == QStringLiteral("固定 Z 色标")
        && colorMode->itemText(1) == QStringLiteral("动态＋直方图均衡"));
    auto *depthColorMode = window.depth()->findChild<QComboBox *>("rvDepthColorMode");
    check("CHINESE_DEPTH_COLOR_MODES_AND_FIXED_DEFAULT", depthColorMode && depthColorMode->count() == 2
        && depthColorMode->currentIndex() == 0 && depthColorMode->itemText(0) == QStringLiteral("固定色标")
        && depthColorMode->itemText(1) == QStringLiteral("动态＋直方图均衡"));
    auto *about = window.menuBar()->findChild<QAction *>("aboutAction");
    check("CHINESE_ABOUT_MENU",about && window.menuBar()->actions().contains(about)
        && about->text()==QStringLiteral("关于"));
    if(about)about->trigger();
    auto *aboutDialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
    bool aboutName=false, aboutVersion=false, aboutLogo=false;
    if(aboutDialog){
        for(auto *label:aboutDialog->findChildren<QLabel *>()){
            aboutName |= label->text()==QStringLiteral("触想工作台");
            aboutVersion |= label->text()==QStringLiteral("v%1 · 内测版").arg(AppEdition::version());
            aboutLogo |= !label->pixmap().isNull();
        }
    }
    check("ABOUT_BRANDING",aboutDialog && aboutDialog->windowTitle()==QStringLiteral("关于")
        && aboutName && aboutVersion && aboutLogo && !window.windowIcon().isNull());
    if(aboutDialog)aboutDialog->reject();
    check("CHINESE_IMAGING_SCHEMES",models&&models->count()==25&&models->itemText(21).contains(QStringLiteral("边界约束"))
        &&models->itemText(23).contains(QStringLiteral("近物增强"))&&models->itemText(24).contains(QStringLiteral("近物增强"))&&models->itemText(9)==QStringLiteral("双距离 Benefit（预览）")&&models->itemText(0)==QStringLiteral("上位机辅助推理")
        &&models->itemText(1)==QStringLiteral("上位机辅助推理G")&&models->itemText(2)==QStringLiteral("上位机辅助推理B")
        &&models->itemText(3)==QStringLiteral("板端推理")&&models->itemText(4)==QStringLiteral("板端推理高精度")
        &&models->itemText(5)==QStringLiteral("原生 ToF 8×8 普通")&&models->itemText(6)==QStringLiteral("原生 ToF 8×8 高精度")
        &&models->itemText(7)==QStringLiteral("原生 ToF 16×16 普通")&&models->itemText(8)==QStringLiteral("原生 ToF 16×16 高精度"));
    check("CHINESE_SHARED_CONTROL_LABELS",controlsPresent&&depthStart->text()==cameraStart->text()
        &&depthStop->text()==cameraStop->text()&&depthReconnect->text()==cameraReconnect->text());
    check("CHINESE_IMAGING_SCHEME_TOOLTIP",models&&models->toolTip()==QString::fromUtf8("选择深度图和原视频共享会话的成像方案。"));
    check("REMOVED_DEPTH_UI",!window.findChild<QPushButton *>("rvUniDepthCorrectionPoints")
        && !window.findChild<QPushButton *>("rvUniDepthDiagnostic")
        && !window.findChild<QPushButton *>("rvUniDepthDiagnosticSequence")
        && !window.findChild<QLabel *>("rvDepthInfo"));
    const auto *depthFps=window.findChild<QLabel *>("depthFpsLabel");
    const auto *depthSave=window.findChild<QPushButton *>("depthMapSave");
    check("DEPTH_FPS_AND_SAVE_PRESENT",depthFps&&depthSave&&depthSave->isVisible()
        && depthSave->parentWidget()==depthFps->parentWidget()
        && depthSave->text()==QString::fromUtf8("保存深度图"));
    check("REMOVED_IMAGING_ACTIONS",!window.findChild<QAction *>("rvDepthCoverageAction")
        && !window.findChild<QAction *>("rvStreamAddressAction")
        && !window.findChild<QAction *>("rvBlackOutsideRangeAction")
        && !window.findChild<QAction *>("rvTofProjectionAction") && window.menuBar()->actions().size()==4);
    auto *blackOutside=window.findChild<QCheckBox *>("depthBlackOutsideRange");
    check("BLACK_OUTSIDE_FOLLOWS_SAVE_IN_DEPTH_FOOTER",blackOutside&&blackOutside->isVisible()&&depthSave
        && blackOutside->parentWidget()==depthSave->parentWidget()
        && (blackOutside->x()>depthSave->x()||blackOutside->y()>depthSave->geometry().bottom())
        && blackOutside->text()==QString::fromUtf8("超范围黑色"));
    if(blackOutside){
        const auto settings=ImageDisplaySettings::shared();
        const bool priorBlack=settings->blackOutsideRange();
        blackOutside->click();
        check("BLACK_OUTSIDE_CONTROL_UPDATES_SHARED_PALETTE",settings->blackOutsideRange()!=priorBlack
            && QSettings().value("imageDisplay/blackOutsideRange").toBool()==settings->blackOutsideRange());
        settings->setBlackOutsideRange(priorBlack);
    }
    auto *cameraInfo=window.findChild<QLabel *>("rtspCameraVideoInfo");
    auto *rotation=window.findChild<QComboBox *>("rvDisplayRotation");
    auto *cameraCanvas=window.findChild<QWidget *>("rtspCameraLatestFrame");
    check("ROTATION_ON_CAMERA_FOOTER_RIGHT",rotation&&cameraInfo
        && rotation->parentWidget()==cameraInfo->parentWidget()&&rotation->x()>cameraInfo->x()
        && rotation->count()==4&&!window.findChild<QMenu *>("rvImagingSettingsMenu"));
    if(rotation&&cameraCanvas){
        const int priorRotation=window.depth()->displayRotationDegrees();
        const int selected=(priorRotation+90)%360;
        rotation->setCurrentIndex(rotation->findData(selected));
        check("ROTATION_STILL_LINKS_DEPTH_AND_CAMERA",window.depth()->displayRotationDegrees()==selected
            && cameraCanvas->property("displayRotationDegrees").toInt()==selected);
        rotation->setCurrentIndex(rotation->findData(priorRotation));
    }
    {
        auto *angleButton=window.depth()->findChild<QPushButton*>("rvNativeTofAngle");
        auto *native=static_cast<RvDepthView*>(window.depth()->findChild<QWidget*>("rvNativeDepthCanvas"));
        auto *host=static_cast<RvDepthView*>(window.depth()->findChild<QWidget*>("rvAssistDepthCanvas"));
        const auto priorScheme=session->currentImagingScheme();
        const auto priorGlobal=window.depth()->displayRotationDegrees();
        const auto priorInput=session->assistInputRotationDegrees();
        check("NATIVE_ANGLE_DEFAULT_90_HOST_HIDDEN",angleButton&&native&&host&&angleButton->isHidden()
            &&window.depth()->nativeTofRotationDegrees()==90&&native->nativeDisplayRotationDegrees()==90);
        session->selectImagingScheme("board_native_tof48",{});settle(20);
        check("NATIVE_ANGLE_VISIBLE_FOR_ORDINARY",angleButton&&!angleButton->isHidden());
        QByteArray raw(48*32*4,0);
        for(int i=0;i<48*32;++i){float value=.2f+.001f*i;quint32 bits;std::memcpy(&bits,&value,4);qToLittleEndian(bits,raw.data()+4*i);}
        window.depth()->acceptRvDepth(raw,{{"width",48},{"height",32},{"depth_unit","sensor_radial_m_float32"},{"frame_id",123},{"generation",456}});
        settle(80);
        const auto frozen=window.depth()->snapshot();
        const auto chooseAngle=[&](int degrees,bool accept){
            bool opened=false;
            QTimer::singleShot(0,&window,[&]{
                if(auto *dialog=qobject_cast<QInputDialog*>(QApplication::activeModalWidget())){
                    opened=dialog->objectName()=="rvNativeTofAngleDialog"&&dialog->intMinimum()==0&&dialog->intMaximum()==359;
                    dialog->setIntValue(degrees);dialog->done(accept?QDialog::Accepted:QDialog::Rejected);
                }
            });
            angleButton->click();return opened;
        };
        bool geometry=true,readout=true;
        const auto checkMirroredView=[&] {
            const auto rendered=native->grab().toImage();
            const double radians=((window.depth()->nativeTofRotationDegrees()+window.depth()->displayRotationDegrees())%360)*std::acos(-1.)/180.;
            const double c=std::cos(radians),s=std::sin(radians);
            const auto area=QRectF(native->rect()).adjusted(8,8,-8,-8);
            const double scale=std::min(area.width()/(48*std::abs(c)+32*std::abs(s)),area.height()/(48*std::abs(s)+32*std::abs(c)));
            // Check asymmetric source locations after screen-horizontal mirroring.
            for(const QPoint index:{QPoint(5,7),QPoint(39,21)}){
                const QPointF source(index.x()+.5-24,index.y()+.5-16);
                const QPointF point=area.center()+QPointF(-(c*source.x()-s*source.y()),s*source.x()+c*source.y())*scale;
                geometry&=rendered.pixelColor((point*rendered.devicePixelRatio()).toPoint())==QColor(native->colorAt(index.x(),index.y()));
                QMouseEvent hover(QEvent::MouseMove,point,native->mapToGlobal(point.toPoint()),Qt::NoButton,Qt::NoButton,Qt::NoModifier);
                QApplication::sendEvent(native,&hover);
                const float expected=.2f+.001f*(index.y()*48+index.x());
                readout&=native->property("lastHoverText").toString()==QString("(%1, %2) dToF radial: %3 m")
                    .arg(index.x()).arg(index.y()).arg(expected,0,'f',4);
            }
        };
        for(int angle:{90,37,180,270,0}){
            check(QString("NATIVE_ANGLE_DIALOG_ACCEPTS_%1").arg(angle),chooseAngle(angle,true));
            for(int global:{0,90,180,270}){
                window.depth()->setDisplayRotationDegrees(global);checkMirroredView();
            }
            window.depth()->setDisplayRotationDegrees(priorGlobal);
            const auto current=window.depth()->snapshot();
            check(QString("NATIVE_ANGLE_PRESERVES_DATA_AND_UNIDEPTH_%1").arg(angle),current.metresFloat32LE==raw
                &&current.depthImage==frozen.depthImage&&current.metadata["native_tof_display_rotation_degrees"]==angle
                &&current.metadata["native_tof_display_mirror_horizontal"]==true
                &&host->displayRotationDegrees()==priorGlobal&&window.depth()->displayRotationDegrees()==priorGlobal
                &&session->assistInputRotationDegrees()==priorInput);
        }
        check("NATIVE_MIRROR_AFTER_ROTATION_PIXEL_GEOMETRY",geometry);
        check("NATIVE_MIRROR_HOVER_RETURNS_ORIGINAL_SAMPLE",readout);
        check("NATIVE_ANGLE_CANCEL_KEEPS_VALUE",chooseAngle(123,false)&&window.depth()->nativeTofRotationDegrees()==0);
        chooseAngle(137,true);
        session->selectImagingScheme("board_native_tof48_high_accuracy",{});settle(20);
        check("NATIVE_ANGLE_SHARED_BY_BOTH_MODES",!angleButton->isHidden()&&native->nativeDisplayRotationDegrees()==137);
        {DepthMapWidget reopened;check("NATIVE_ANGLE_SAVED_ON_REOPEN",reopened.nativeTofRotationDegrees()==137
            &&QSettings().value("depth/nativeTofRotationDegrees").toInt()==137);}
        chooseAngle(90,true);
        window.depth()->acceptRvDepth(raw,{{"width",48},{"height",32},{"depth_unit","sensor_radial_m_float32"},{"frame_id",124},{"generation",457}});
        geometry=true;readout=true;
        for(int global:{0,90,180,270}){window.depth()->setDisplayRotationDegrees(global);checkMirroredView();}
        window.depth()->setDisplayRotationDegrees(priorGlobal);
        const auto highSnapshot=window.depth()->snapshot();
        check("NATIVE_HIGH_ACCURACY_MIRROR_AND_RAW_SNAPSHOT",geometry&&readout
            &&highSnapshot.metresFloat32LE==raw&&highSnapshot.depthImage==frozen.depthImage
            &&highSnapshot.metadata["native_tof_display_mirror_horizontal"]==true);
        settle(80);window.depth()->grab().save(path+".native-tof-angle.png");
        if (depthColorMode && colorMode && native) {
            const int previousPointMode = colorMode->currentIndex();
            const auto previousPointSetting = QSettings().value("pointCloud/colorMode");
            const auto *apply = window.depth()->findChild<QPushButton *>("rvColorRangeApply");
            depthColorMode->setCurrentIndex(1);
            QElapsedTimer colorWait;
            colorWait.start();
            while (!native->hasRenderableFrame() && colorWait.elapsed() < 2000) settle(20);
            check("DEPTH_DYNAMIC_RECOLORS_CURRENT_NATIVE_FRAME", native->hasRenderableFrame()
                && native->colorAt(47, 31) == PointCloudColorScale::jet(1.)
                && native->colorAt(47, 31) != highSnapshot.depthImage.pixel(47, 31));
            check("DEPTH_DYNAMIC_HIDES_RANGE_CONTROLS", apply && apply->isHidden()
                && blackOutside && blackOutside->isHidden());
            check("DEPTH_COLOR_MODE_DOES_NOT_CHANGE_POINT_CLOUD", colorMode->currentIndex() == previousPointMode
                && QSettings().value("pointCloud/colorMode") == previousPointSetting);
            colorMode->setCurrentIndex(1);
            colorMode->setCurrentIndex(0);
            check("POINT_CLOUD_COLOR_MODE_DOES_NOT_CHANGE_DEPTH", depthColorMode->currentIndex() == 1
                && QSettings().value("depth/colorMode").toString() == "dynamic"
                && native->colorAt(47, 31) == PointCloudColorScale::jet(1.));
            colorMode->setCurrentIndex(previousPointMode);
            {
                DepthMapWidget reopened;
                const auto *reopenedMode = reopened.findChild<QComboBox *>("rvDepthColorMode");
                check("DEPTH_COLOR_MODE_PERSISTS_ON_REOPEN", reopenedMode && reopenedMode->currentIndex() == 1);
            }
            const auto saved = window.depth()->snapshot();
            check("DYNAMIC_NATIVE_DEPTH_SAVES_FIXED_PALETTE_AND_METRES", saved.metresFloat32LE == raw
                && !saved.depthImage.isNull() && saved.depthImage == highSnapshot.depthImage);
            depthColorMode->setCurrentIndex(0);
            check("DEPTH_FIXED_RESTORES_RANGE_CONTROLS_AND_COLORS", apply && !apply->isHidden()
                && blackOutside && !blackOutside->isHidden() && native->presentationImage() == highSnapshot.depthImage);
        }
        window.depth()->clearRvDepth(QString());session->selectImagingScheme(priorScheme,{});
        check("NATIVE_ANGLE_HIDDEN_FOR_UNIDEPTH",angleButton->isHidden()&&host->displayRotationDegrees()==priorGlobal);
    }
    auto *minimum=window.findChild<QDoubleSpinBox *>("rvColorMinimum");
    auto *maximum=window.findChild<QDoubleSpinBox *>("rvColorMaximum");
    auto *applyRange=window.findChild<QPushButton *>("rvColorRangeApply");
    check("COLOR_RANGE_ON_DEPTH_FOOTER",minimum&&maximum&&applyRange&&depthFps&&blackOutside
        && depthFps->parentWidget()->isAncestorOf(minimum)&&depthFps->parentWidget()->isAncestorOf(maximum)
        && applyRange->parentWidget()==depthFps->parentWidget()
        && applyRange->text()==QString::fromUtf8("应用"));
    if(minimum&&maximum&&applyRange){
        const auto settings=ImageDisplaySettings::shared();
        const double oldMin=settings->colorMinimum(),oldMax=settings->colorMaximum();
        QString invalidText="1e1";
        int cursor=invalidText.size();
        check("COLOR_RANGE_REJECTS_NON_DECIMAL_AND_OUTSIDE_LIMITS",minimum->validate(invalidText,cursor)==QValidator::Invalid
            && minimum->minimum()==.01&&maximum->maximum()==11
            && !settings->setColorRange(0,11)&&!settings->setColorRange(.01,11.01));
        maximum->setValue(1);
        minimum->setValue(2);
        check("COLOR_RANGE_DISALLOWS_INVERTED_VALUES",!applyRange->isEnabled()
            && settings->colorMinimum()==oldMin&&settings->colorMaximum()==oldMax);
        minimum->setValue(.01);
        maximum->setValue(11);
        check("COLOR_RANGE_EDIT_WAITS_FOR_APPLY",settings->colorMinimum()==oldMin&&settings->colorMaximum()==oldMax);
        applyRange->click();
        check("COLOR_RANGE_APPLIES_LIMITS",settings->colorMinimum()==.01&&settings->colorMaximum()==11);
        minimum->setValue(oldMin);
        maximum->setValue(oldMax);
        applyRange->click();
    }
    check("CAMERA_ONLY_RESOLUTION_AND_FPS",cameraInfo&&cameraInfo->x()==0
        && cameraInfo->text()==QString::fromUtf8("分辨率：- | FPS：-")
        && !window.findChild<QComboBox *>("rvCameraResolution")
        && !window.findChild<QLabel *>("rtspCameraState")
        && !window.findChild<QLabel *>("rtspCameraDetail"));
    QImage syntheticVideo(576,324,QImage::Format_RGB32);
    syntheticVideo.fill(Qt::black);
    emit session->cameraFrameReady(syntheticVideo);
    check("CAMERA_RESOLUTION_USES_RECEIVED_FRAME",cameraInfo&&cameraInfo->text().contains(QStringLiteral("576×324")));
    {
        auto *page=window.findChild<RtspCameraPage*>();auto *canvas=window.findChild<QWidget*>("rtspCameraLatestFrame");
        bool geometry=page&&canvas;const int priorRotation=page?page->displayRotationDegrees():0;
        if(geometry)for(int degrees:{0,90,180,270}){
            page->setDisplayRotationDegrees(degrees);canvas->grab();
            const auto rect=canvas->property("presentationRect").toRectF();
            const double expected=(degrees==90||degrees==270)?324./576:576./324;
            geometry&=rect.height()>0&&std::abs(rect.width()/rect.height()-expected)<1e-6&&page->currentFrameImage()==syntheticVideo;
        }
        check("HOST_CAMERA_ASPECT_ROTATION_AND_RAW_PIXELS",geometry);
        if(page)page->setDisplayRotationDegrees(priorRotation);
        auto *cameraDock=window.findChild<QDockWidget*>("rtspCameraDock");
        session->selectImagingScheme(visibleHostScheme,{});
        emit session->cameraFrameReady(syntheticVideo);
        check("HOST_RESTORES_CAMERA_DOCK",cameraDock&&!cameraDock->isHidden()&&cameraDock->toggleViewAction()->isEnabled());
        check("HOST_CAMERA_RETURN_TO_ORIGINAL_ASPECT",canvas&&canvas->property("presentationSize").toSizeF()==QSizeF(576,324)&&page&&page->currentFrameImage()==syntheticVideo);
    }
    emit session->streamCleared();
    if (auto *canvas=static_cast<RvDepthView *>(window.findChild<QWidget *>("rvAssistDepthCanvas"))) {
        const auto model=QLatin1String(RvCameraView::UniDepthVgaNative48);
        const auto &profile=RvCameraView::outputProfile(model);
        const int width=profile.outputWidth,height=profile.outputHeight,pixels=width*height;
        QByteArray metres(pixels*4,'\0'), diagnostic(profile.depthBytes()+2*RvDepthDiagnostic::ReasonBytes,'\0');
        for(int i=0;i<pixels;++i){
            if(i%width>=width/2)qToLittleEndian<quint32>(0x40000000,metres.data()+i*4);
            qToLittleEndian<quint32>(0x3fc00000,diagnostic.data()+i*4);
        }
        const QString policy=QLatin1String(RvAssistFusion::FieldOfViewPolicy);
        const QJsonObject fit{{"fusion_mode","global_scale"},{"scale",1},{"local_factor_limit",1},
            {"output_policy",policy},{"fov_geometry_only",true},{"fov_pixels",pixels/2}};
        const QJsonObject metadata{{"width",width},{"height",height},{"depth_unit","camera-Z_m_float32"},
            {"assist_host_model",model},{"assist_experiment","G"},{"assist_input_orientation_checked",true},
            {"assist_diagnostic_capture",true},{"assist_diagnostic_payload","mono_reasons_v1"},
            {"assist_output_policy",policy},{"assist_camera_profile","wide"},{"assist_output_restored_to_calibrated_grid",true},{"assist_output_grid",RvCameraView::PortraitGrid},{"assist_model_depth_size",QJsonArray{640,480}},{"assist_model_crop_xywh",QJsonArray{140,0,360,480}},
            {"assist_input_rotation_degrees",0},{"dtof_fov_correction",1},{"rectify_map_sha256",profile.mapSha},
            {"assist_graph_sha256",profile.graphSha},{"depth_K",RvCameraView::intrinsics(profile)},{"assist_fusion",fit}};
        {
            std::vector<float> decoded;RvDepthCoverage::DepthField field;
            check("FUSED_DEPTH_SCAN_PRESERVES_GRID",RvDepthCoverage::decodeDepth(metres,metadata,decoded,field)
                &&field.sourceRect==QRect(0,0,width,height)&&decoded.size()==size_t(pixels)
                &&decoded[0]==0&&decoded[size_t(width/2)]==2);
            auto mismatch=metadata;auto wrongFit=fit;wrongFit["fov_pixels"]=pixels/2+1;mismatch["assist_fusion"]=wrongFit;
            check("FUSED_DEPTH_SCAN_REJECTS_MASK_COUNT",RvDepthCoverage::decodeDepth(metres,mismatch,decoded,field)&&!field.valid());
            auto invalid=metres;qToLittleEndian<quint32>(0x7fc00000,invalid.data());
            check("FUSED_DEPTH_SCAN_REJECTS_NONFINITE",!RvDepthCoverage::decodeDepth(invalid,metadata,decoded,field)&&decoded.empty());
            auto wrongIdentity=metadata;wrongIdentity["assist_graph_sha256"]="wrong";
            check("FUSED_DEPTH_SCAN_REJECTS_GRAPH_FIELD",RvDepthCoverage::decodeDepth(metres,wrongIdentity,decoded,field)&&!field.valid());
        }
        const auto priorColoredFrames=canvas->property("coloredFrames").toULongLong();
        window.depth()->acceptAssistSnapshot(metres,metadata,{},RvTofFrame{},diagnostic);
        QElapsedTimer colorWait;
        colorWait.start();
        while(canvas->property("coloredFrames").toULongLong()==priorColoredFrames && colorWait.elapsed()<2000)
            settle(20);
        settle(20);
        const auto area=canvas->property("presentationRect").toRectF();
        const QPointF point(area.left()+area.width()/4,area.center().y());
        QMouseEvent move(QEvent::MouseMove,point,canvas->mapToGlobal(point.toPoint()),Qt::NoButton,Qt::NoButton,Qt::NoModifier);
        QApplication::sendEvent(canvas,&move);
        const auto hover=canvas->property("lastHoverText").toString();
        const auto predictionText=QCoreApplication::translate("RvDepthView","(%1, %2) prediction: %3 m camera-Z")
            .arg(0).arg(0).arg(1.5,0,'f',4).section(')',1).trimmed();
        check("OUTSIDE_FIELD_HOVER_ONE_LINE",hover.contains(predictionText)
            && !hover.contains('\n') && canvas->depthAt(width/4,height/2)==0);
        if (depthColorMode) {
            const auto fixed = window.depth()->snapshot();
            depthColorMode->setCurrentIndex(1);
            check("DEPTH_DYNAMIC_HOST_EQUALIZES_DISPLAYED_SAMPLES", canvas->colorAt(0, 0)
                == PointCloudColorScale::jet(std::pow(.5, .65))
                && canvas->colorAt(width - 1, 0) == PointCloudColorScale::jet(1.));
            const auto saved = window.depth()->snapshot();
            check("DYNAMIC_HOST_DEPTH_SAVES_MASKED_FIXED_IMAGE_AND_METRES", saved.metresFloat32LE == metres
                && !saved.depthImage.isNull() && saved.depthImage == fixed.depthImage);
            window.depth()->acceptAssistSnapshot(metres, metadata, {});
            check("DEPTH_DYNAMIC_HOST_KEEPS_INVALID_DEPTH_BLACK", canvas->colorAt(0, 0) == qRgb(0, 0, 0)
                && canvas->colorAt(width - 1, 0) == PointCloudColorScale::jet(1.));
            depthColorMode->setCurrentIndex(0);
        }
        window.depth()->clearAssistDepth({});
    } else {
        check("OUTSIDE_FIELD_HOVER_ONE_LINE",false);
    }
    {
        const auto model=visibleHostModel;
        const auto &vga=RvCameraView::outputProfile(model);
        session->selectImagingScheme(visibleHostScheme,{});
        check("PORTRAIT_STOPPED_SELECTION",session->userStopped()&&session->assistHostModel()==model
            &&models->currentData()==visibleHostScheme&&window.depth()->selectedWidth()==480&&window.depth()->selectedHeight()==640);
        RvSessionController reopened;
        check("PORTRAIT_SELECTION_PERSISTS",reopened.assistHostModel()==model&&reopened.assistExperiment()=="B");
        QByteArray metres(vga.depthBytes(),0),diagnostic(vga.depthBytes()+2*RvDepthDiagnostic::ReasonBytes,0);
        for(int i=0;i<vga.depthBytes()/4;++i){
            if(i%480>=240)qToLittleEndian<quint32>(0x40000000,metres.data()+i*4);
            qToLittleEndian<quint32>(0x3fc00000,diagnostic.data()+i*4);
        }
        const auto policy=QString::fromLatin1(RvAssistFusion::FieldOfViewPolicy);
        const QJsonObject fit{{"fusion_mode","global_scale"},{"scale",1},{"local_factor_limit",1},
            {"output_policy",policy},{"fov_geometry_only",true},{"fov_pixels",640*480/2}};
        const QJsonObject metadata{{"width",480},{"height",640},{"depth_unit","camera-Z_m_float32"},
            {"assist_host_model",model},{"assist_experiment","B"},{"assist_input_orientation_checked",true},
            {"assist_diagnostic_capture",true},{"assist_diagnostic_payload","mono_reasons_v1"},
            {"assist_output_policy",policy},{"assist_camera_profile","wide"},{"assist_output_restored_to_calibrated_grid",true},{"assist_output_grid",RvCameraView::DepthPro2Grid},{"depth_stride",vga.outputWidth*4},
            {"assist_input_rotation_degrees",0},{"dtof_fov_correction",1},{"rectify_map_sha256",vga.mapSha},
            {"assist_graph_sha256",vga.graphSha},{"depth_K",RvCameraView::intrinsics(vga)},{"assist_fusion",fit}};
        QImage rgb(480,640,QImage::Format_RGB888);rgb.fill(Qt::black);
        window.depth()->acceptAssistSnapshot(metres,metadata,rgb,RvTofFrame{},diagnostic);
        auto *canvas=static_cast<RvDepthView *>(window.depth()->findChild<QWidget *>("rvAssistDepthCanvas"));
        const auto snapshot=window.depth()->snapshot();
        check("PORTRAIT_METRIC_SNAPSHOT_AND_SIDE_DISPLAY",canvas&&canvas->depthAt(120,320)==0&&canvas->depthAt(360,320)==2
            && !canvas->property("sidePredictionActive").toBool()&&snapshot.metresFloat32LE==metres
            &&snapshot.cameraImage.size()==QSize(480,640)&&snapshot.depthImage.size()==QSize(480,640));
        if(canvas){
            const int rotation=canvas->displayRotationDegrees();
            canvas->setDisplayRotationDegrees(0);
            const auto rendered=canvas->grab().toImage();
            const auto area=canvas->property("presentationRect").toRectF();
            check("DEPTHPRO2_DISPLAY_REMAINS_UNMIRRORED",!area.isEmpty()
                &&rendered.pixelColor((QPointF(area.left()+area.width()/4,area.center().y())*rendered.devicePixelRatio()).toPoint())==QColor(canvas->colorAt(120,320))
                &&rendered.pixelColor((QPointF(area.left()+area.width()*3/4,area.center().y())*rendered.devicePixelRatio()).toPoint())==QColor(canvas->colorAt(360,320))
                &&!snapshot.metadata.contains("native_tof_display_mirror_horizontal"));
            const auto hasAspect=[&](int degrees,int width,int height){
                canvas->setDisplayRotationDegrees(degrees);
                const auto rendered=canvas->grab();
                const auto rect=canvas->property("presentationRect").toRectF();
                out<<"PORTRAIT_DRAW_RECT "<<degrees<<' '<<rect.width()<<'x'<<rect.height()<<'\n';
                return !rendered.isNull()&&!rect.isEmpty()
                    &&std::abs(rect.width()/rect.height()-double(width)/height)<.001;
            };
            check("PORTRAIT_RENDERED_ASPECT_RATIO",hasAspect(0,3,4)&&hasAspect(90,4,3));
            canvas->holdFrame();
            check("PORTRAIT_HELD_FRAME_RETAINS_ASPECT",hasAspect(0,3,4));
            canvas->setDisplayRotationDegrees(rotation);
        }
        window.depth()->clearAssistDepth({});
    }
    session->selectImagingScheme(visibleHostScheme,{});
    auto *view=window.tactile()->display()->findChild<TactileCanvas *>("tactileSceneView");
    check("TACTILE_WIDGET_READY",view&&view->ready());
    const auto *tactile=window.tactile()->display();
    check("FIRST_RUN_136_TACTILE_OUTPUT_POINTS",tactile->displayPointCount()==136);
    check("OFFLINE_TACTILE_WAITS_FOR_DEVICE",!tactile->frame().valid&&tactile->history().samples().empty()
        &&tactile->findChild<QPushButton *>("tactileConnect")->isEnabled()&&!tactile->hasDisplayBaseline());
    check("TACTILE_CONNECTION_SETTINGS_OPEN_WITHOUT_SENSOR",tactile->findChild<QPushButton *>("tactileConnectionSettings")->isChecked());
    check("TACTILE_DEFAULT_REQUEST_GAP_10MS",tactile->findChild<QSpinBox *>("tactileInterval")->value()==10);
    window.grab().save(path+".png");
    const auto device=RvDeviceStore().active();
    auto temporary=device;temporary.temporaryFovCalibration=true;
    check("TEMPORARY_CALIBRATION_EXPLICIT_PROFILE_ROUNDTRIP",!device.temporaryFovCalibration
        &&!RvDeviceProfile::fromJson(temporary.json()).temporaryFovCalibration);
    const QString calibrationGeneration(32,'a');
    const QJsonObject calibration{{"schema",1},{"run_id","dtof_"+calibrationGeneration},
        {"sensor_fov_correction",6},{"processing_fov_correction",1},{"temporary_calibration",true}};
    check("TEMPORARY_CALIBRATION_REQUIRES_OPT_IN",!RvCaptureCalibration::valid(calibration,calibrationGeneration,1,false)
        &&RvCaptureCalibration::valid(calibration,calibrationGeneration,1,true));
    check("TEMPORARY_CALIBRATION_REJECTS_STALE_GENERATION",!RvCaptureCalibration::valid(calibration,QString(32,'b'),1,true));
    auto wrongCalibration=calibration;wrongCalibration["temporary_calibration"]=false;
    check("TEMPORARY_CALIBRATION_REJECTS_HIDDEN_MISMATCH",!RvCaptureCalibration::valid(wrongCalibration,calibrationGeneration,1,true));
    check("TEMPORARY_CALIBRATION_REJECTS_OTHER_GEOMETRY",!RvCaptureCalibration::valid(calibration,calibrationGeneration,2,true));
    QJsonObject annotated;RvCaptureCalibration::annotate(annotated,{{"tof_calibration",calibration}});
    check("TEMPORARY_CALIBRATION_RETAINS_SENSOR_IDENTITY",annotated["sensor_fov_correction"]==6
        &&annotated["processing_fov_correction"]==1&&annotated["temporary_fov_calibration"]==true);
    const int priorDirection=device.inputRotation==180?0:180;
    const QString legacyKey="depth/device/"+device.id
        +(device.cameraMountRotation==180?"/cameraMount180":"")+"/inputRotation";
    QSettings().setValue(legacyKey,priorDirection);
    session->reloadDeviceProfiles();
    check("RELOAD_PRESERVES_LEGACY_INPUT_DIRECTION",session->assistInputRotationDegrees()==priorDirection);
    {
        RvSessionController reopened;
        check("STARTUP_PRESERVES_LEGACY_INPUT_DIRECTION",reopened.assistInputRotationDegrees()==priorDirection);
    }
    {
        RvDeviceManagerDialog devices(session);
        auto *direction=devices.findChild<QComboBox *>("rvDeviceRotation");
        const auto *usb=devices.findChild<QPushButton *>("rvDeviceConnectUsb");
        const auto *grid=devices.findChild<QPushButton *>("rvDeviceCheckRgbLsc");
        const auto *recover=devices.findChild<QPushButton *>("rvDeviceRecover");
        const auto *maintain=devices.findChild<QPushButton *>("rvDeviceMaintainCapture");
        const auto sdk=session->depthSdk()->captureDiagnostics();
        check("SDK_DEVICE_MANAGER_READY",session->depthSdk()->available()
            &&sdk["sdk_version"]=="3.4.0"&&sdk["abi_version"]==3);
        check("SDK_DEVICE_MANAGER_HAS_USB_AND_REPAIR",usb&&!grid&&recover&&maintain);
        check("DEVICE_MANAGER_NO_MANUAL_TRUST_FIELDS",!devices.findChild<QWidget *>("rvDeviceConfirm")
            &&!devices.findChild<QWidget *>("rvDeviceCameraMount")&&!devices.findChild<QWidget *>("rvDeviceTemporaryFov"));
        check("DEVICE_MANAGER_SHOWS_EFFECTIVE_DIRECTION",direction&&direction->count()==2
            &&direction->currentData().toInt()==priorDirection);
        devices.connectViaUsb();
        auto *status=devices.findChild<QLabel *>("rvDeviceStatus");
        check("USB_CONNECT_OFFLINE_GUARD",status&&!devices.operationPending()&&session->depthSdk()->userStopped()
            &&status->text()==QCoreApplication::translate("RvDeviceManagerDialog","USB connection is unavailable in offline mode."));
        auto *product=devices.findChild<QPushButton *>("rvDeviceConnectProduct");
        if (status && product) { status->clear(); product->click(); }
        check("PRODUCT_SN_CONNECT_OFFLINE_GUARD",product && status && !devices.operationPending()
            && session->depthSdk()->userStopped() && session->depthSdk()->selectedProduct().id.isEmpty()
            && status->text()==QCoreApplication::translate("RvDeviceManagerDialog","USB connection is unavailable in offline mode."));
    }
    language.setLanguage(LanguageManager::Language::English);settle(100);
    check("ENGLISH_WINDOW",window.windowTitle()==QStringLiteral("触想工作台（内测版）"));
    check("ENGLISH_ABOUT_MENU",about && about->text()=="About");
    check("ENGLISH_IMAGING_SCHEMES",models&&models->count()==25&&models->itemText(21).contains("Edge (trial)")
        &&models->itemText(23).contains("Near (trial)")&&models->itemText(24).contains("Near (trial)")&&models->itemText(9)=="Dual ToF Benefit (preview)"&&models->itemText(0)=="Host-assisted inference"
        &&models->itemText(1)=="Host-assisted inference G"&&models->itemText(2)=="Host-assisted inference B"
        &&models->itemText(3)=="Board inference"&&models->itemText(4)=="Board inference high accuracy"
        &&models->itemText(5)==QStringLiteral("8×8 ToF standard")&&models->itemText(6)==QStringLiteral("8×8 ToF high accuracy")
        &&models->itemText(7)==QStringLiteral("16×16 ToF standard")&&models->itemText(8)==QStringLiteral("16×16 ToF high accuracy"));
    check("ENGLISH_IMAGING_SCHEME_TOOLTIP",models&&models->toolTip()=="Select the imaging scheme for the shared depth and camera session.");
    {
        QSettings settings;
        const auto oldUrl=settings.value("camera/streamUrlV4");
        settings.setValue("camera/streamUrlV4","rtsp://127.0.0.1/obsolete");
        RvSessionController reopened;
        check("DEVICE_PROFILE_OVERRIDES_OLD_CUSTOM_URL",reopened.controlledSource()
            && reopened.streamUrl()==reopened.deviceProfile().streamUrl());
        if(oldUrl.isValid())settings.setValue("camera/streamUrlV4",oldUrl);
        else settings.remove("camera/streamUrlV4");
    }
    if (qEnvironmentVariable("RV_TEST_OFFLINE_ONLY")=="1") {
        auto *sdk = session->depthSdk();
        const QByteArray fakeSerial("0123456789abcdef");
        const auto prepareConfirmation = [&] {
            sdk->m_request = DepthSdkClient::ConnectionRequest{CXWL_DEPTH_TARGET_USB, 0, {}, {}, fakeSerial};
            sdk->m_usbConfirming = true;
        };
        prepareConfirmation();
        const auto revision = sdk->stopRevision();
        sdk->confirmUsbNetwork("fedcba9876543210", revision, true);
        sdk->confirmUsbNetwork(fakeSerial, revision + 1, true);
        check("USB_NETWORK_CONSENT_BOUND_TO_CAMERA_AND_REQUEST", sdk->m_usbConfirming
            && sdk->m_request && !sdk->m_usbChecking && !sdk->canManageDevices()
            && sdk->selectDevice("other") == CXWL_DEPTH_BUSY && sdk->removeDevice("other") == CXWL_DEPTH_BUSY);
        bool promptedForCamera = false;
        QTimer responder;
        QObject::connect(&responder, &QTimer::timeout, &window, [&] {
            auto *prompt = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
            if (!prompt || prompt->objectName() != "rvUsbNetworkPrompt") return;
            promptedForCamera = prompt->defaultButton() == prompt->button(QMessageBox::Cancel)
                && prompt->text().contains(QString::fromLatin1(fakeSerial))
                && prompt->informativeText().contains("DHCP");
            prompt->button(QMessageBox::Cancel)->click();
        });
        responder.start(10);
        emit sdk->usbNetworkRequired(fakeSerial, revision);
        settle(80);
        responder.stop();
        check("USB_NETWORK_DEFAULT_CANCEL_NO_WRITE", promptedForCamera && !sdk->m_usbConfirming
            && !sdk->m_usbChecking && sdk->userStopped());
        prepareConfirmation();
        sdk->stop();
        sdk->confirmUsbNetwork(fakeSerial, revision, true);
        settle(120);
        check("USB_NETWORK_STOP_REVOKES_CONSENT", sdk->stopRevision() != revision
            && !sdk->m_usbChecking && !sdk->m_usbConfirming && sdk->userStopped());
        prepareConfirmation();
        sdk->confirmUsbNetwork(fakeSerial, sdk->stopRevision(), true);
        check("USB_NETWORK_OFFLINE_NEVER_APPLIES", !sdk->m_usbChecking && sdk->userStopped());

        const auto answerUsbSetup=[&](bool existing,bool network,QMessageBox::StandardButton answer,bool cancelPending=false){
            bool prompted=false,noParameters=false;
            QTimer responder;
            QObject::connect(&responder,&QTimer::timeout,&window,[&]{
                auto *prompt=qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
                if(!prompt||prompt->objectName()!="rvUsbSetupPrompt")return;
                prompted=true;
                noParameters=prompt->findChildren<QComboBox *>().isEmpty()
                    && prompt->findChildren<QSpinBox *>().isEmpty();
                const auto expected=!existing
                    ? "A new RV1103 was detected. Go to Settings to add it automatically?"
                    : network ? "The RV1103 connection needs setup. Go to Settings to complete it automatically?"
                              : "RV1103 board files need updating. Go to Settings to update them automatically?";
                noParameters &= prompt->text()==QCoreApplication::translate("SensorMainWindow",expected);
                if(cancelPending)session->depthSdk()->stop();
                prompt->button(answer)->click();
            });
            responder.start(10);
            window.offerUsbSetup({{"state", !existing ? "registration_required" : network ? "network_required" : "update_required"}, {"check_id", 1}});
            settle(50);
            return prompted&&noParameters;
        };
        check("USB_NEW_DEVICE_DECLINE_STAYS_STOPPED",answerUsbSetup(false,false,QMessageBox::No)
            && !window.findChild<RvDeviceManagerDialog *>() && session->userStopped());
        {
            const bool prompted=answerUsbSetup(false,false,QMessageBox::Yes,true);
            auto *manager=window.findChild<RvDeviceManagerDialog *>();
            check("USB_SETUP_STOP_BEFORE_DISPATCH_CANCELS",prompted&&!manager&&session->userStopped());
            if(manager)manager->close();
            settle(30);
        }
        for(int scenario=0;scenario<3;++scenario) {
            const bool prompted=answerUsbSetup(scenario!=0,scenario==2,QMessageBox::Yes);
            auto *manager=window.findChild<RvDeviceManagerDialog *>();
            const auto *usbStatus=manager?manager->findChild<QLabel *>("rvDeviceStatus"):nullptr;
            bool noProcess=true;
            if(manager)for(auto *process:manager->findChildren<QProcess *>())noProcess&=process->state()==QProcess::NotRunning;
            check(QString("USB_SETUP_CONFIRM_AUTOMATICALLY_DISPATCHES_")+QString::number(scenario),prompted
                && manager && manager->isVisible() && usbStatus && noProcess && session->userStopped()
                && usbStatus->text()=="USB connection is unavailable in offline mode.");
            if(manager)manager->close();
            settle(30);
        }
        language.setLanguage(LanguageManager::Language::SimplifiedChinese);settle(30);
        check("USB_NEW_DEVICE_PROMPT_CHINESE",answerUsbSetup(false,false,QMessageBox::No));
        check("USB_UPDATE_PROMPT_CHINESE",answerUsbSetup(true,false,QMessageBox::No));
        language.setLanguage(LanguageManager::Language::English);settle(30);
    }
    runMotionTests(window,language,path,check);
    check("DEPTH_SNAPSHOT_EMPTY_BEFORE_INPUT",window.depth()->snapshot().depthImage.isNull());
    window.resetLayout();settle(100);
    check("RESET_LAYOUT_CAPTURE_STOPPED",session->userStopped());
    check("HOST_ONLY_UI_IMAGE_SAVED",window.grab().save(path+".png"));
    window.close();settle(100);
    check("CLOSE_CAPTURE_STOPPED",session->userStopped());
    out<<"RESULT "<<(pass?"PASS":"FAIL")<<Qt::endl;return pass?0:1;
}
