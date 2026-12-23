// FpgaUartTransport - постоянный UART-сеанс с загрузкой сцены и последними координатами.

#pragma once

#include "fpga/packets/FpgaPacket.h"
#include <QMutex>
#include <QThread>
#include <QWaitCondition>

// FpgaUartConfig - настройки порта, скоростей и интервала UART-сеанса.
struct FpgaUartConfig
{
    QString portName;
    qint32 loadBaudRate = 921600;
    qint32 baudRate = 115200;
    int intervalMs = 20; // между началами пакетов; ноль отключает дополнительную паузу
    bool writeInitialZero = true;
    int writeTimeoutMs = 5000;
    bool debugMode = false; // Пауза после полного аппаратного объекта; без фоновых обновлений.
};

// Порт принадлежит рабочему потоку на весь сеанс. В очереди остаются только
// одна ожидающая сцена и последнее положение; устаревшие положения не накапливаются.
// FpgaUartTransport - постоянный UART-сеанс с загрузкой сцены и последними координатами.
class FpgaUartTransport : public QThread
{
    Q_OBJECT
public:
    explicit FpgaUartTransport(QObject *parent = nullptr);
    ~FpgaUartTransport() override;
    bool startStreaming(const FpgaPacketBundle &bundle, const FpgaUartConfig &config, QString *error = nullptr);
    void stopStreaming();
    void updateScene(const FpgaPacketBundle &bundle);
    void updatePosition(const QByteArray &packet);
    // Удаление вида отменяет ожидающее положение и завершает его передачу одним кадром.
    void finishLayer3d(const QByteArray &disabledPacket);
    bool advanceDebugObject();
    static QByteArray sceneBytes(const FpgaPacketBundle &bundle);

signals:
    void positionRequested();
    void failed(const QString &message);
    void setupComplete();
    void debugObjectStarted(int number, int total, int objectIndex);
    void debugObjectSent(int number, int total, int objectIndex);

protected:
    void run() override;

private:
    bool stopping();
    QMutex m_mutex;
    QWaitCondition m_changed;
    FpgaUartConfig m_config;
    QList<FpgaPacket> m_scene;
    bool m_scenePending = false;
    QByteArray m_position;
    QByteArray m_layer3dOff;
    bool m_stop = false;
    bool m_debugWaiting = false;
    bool m_debugAdvance = false;
};
