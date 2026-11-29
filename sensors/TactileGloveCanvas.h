#pragma once

#include "TactileGloveModel.h"

#include <QImage>
#include <QWidget>

class TactileGloveCanvas final : public QWidget {
    Q_OBJECT
public:
    explicit TactileGloveCanvas(QWidget *parent = nullptr);
    void setHands(tactileGlove::DisplayHands hands);
    void setPreset(tactileGlove::Preset preset);
    void setPressureArrows(bool visible);
    void resetView();
    void frontView();
    double cameraDistance() const { return m_distance; }

protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void wheelEvent(QWheelEvent *) override;

private:
    bool includes(tactileGlove::Hand hand) const;
    QVector3D sceneSize() const;
    QVector3D handOffset(tactileGlove::Hand hand) const;
    void fitView();
    void invalidateView();
    void renderHousing(const QSize &pixelSize, double pixelRatio);

    QImage m_housing;
    QVector<float> m_depth;
    QVector3D m_target;
    QPointF m_previous;
    tactileGlove::DisplayHands m_hands = tactileGlove::DisplayHands::Both;
    tactileGlove::Preset m_preset = tactileGlove::Preset::FingertipContact;
    double m_yaw = 0, m_pitch = -9, m_distance = 500;
    bool m_fit = true, m_arrows = false;
};
