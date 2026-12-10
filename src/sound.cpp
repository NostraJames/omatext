#include "sound.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <QtEndian>

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace omatext {

namespace {

constexpr int Rate = 44100;
constexpr double Pi = 3.14159265358979323846;

// A small fixed-seed generator, so every build makes exactly the same sound.
struct Random {
    quint32 state;
    double next() { // 0..1
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return state / 4294967296.0;
    }
    double between(double low, double high) { return low + (high - low) * next(); }
};

// One band of a resonant body: a two-pole band-pass, applied to the whole buffer.
std::vector<double> bandPass(const std::vector<double> &in, double frequency, double q) {
    const double w = 2 * Pi * frequency / Rate;
    const double alpha = std::sin(w) / (2 * q);
    const double a0 = 1 + alpha, a1 = -2 * std::cos(w), a2 = 1 - alpha;
    std::vector<double> out(in.size());
    double x2 = 0, x1 = 0, y1 = 0, y2 = 0;
    for (size_t i = 0; i < in.size(); ++i) {
        const double y = (alpha * in[i] - alpha * x2 - a1 * y1 - a2 * y2) / a0;
        x2 = x1;
        x1 = in[i];
        y2 = y1;
        y1 = y;
        out[i] = y;
    }
    return out;
}

// Teleprinter chatter: each "chk" is a cluster of tiny impacts (print needles,
// relay contacts) plus a grain of noise, all ringing a cabinet whose resonances
// sit where an old terminal's do: strongest near 2.7 kHz, then 1.35 kHz and 820 Hz.
std::vector<double> chatter(const std::vector<std::pair<double, double>> &strokes, double length, quint32 seed) {
    Random random{seed};
    std::vector<double> hits(size_t(length * Rate), 0.0);
    double at = 0;
    for (const auto &[gap, strength] : strokes) {
        const int impacts = 8 + int(random.next() * 9);
        double t = at;
        for (int k = 0; k < impacts; ++k) {
            if (const size_t i = size_t(t * Rate); i < hits.size())
                hits[i] += strength * random.between(0.5, 1.0) * (random.next() < 0.5 ? -1 : 1);
            t += random.between(0.0015, 0.004);
        }
        const size_t start = size_t(at * Rate);
        for (size_t j = 0; j < size_t(0.03 * Rate) && start + j < hits.size(); ++j)
            hits[start + j] += strength * 0.18 * random.between(-1, 1) * std::exp(-double(j) / Rate * 70);
        at += gap;
    }
    for (double &h : hits)
        h += 0.012 * random.between(-1, 1); // the hiss of the room
    struct Band { double frequency, q, gain; };
    const Band bands[] = {{2700, 14, 1.0}, {1350, 8, 0.7}, {820, 6, 0.7}, {2250, 10, 0.4}, {3250, 10, 0.3}, {460, 4, 0.35}};
    std::vector<double> out(hits.size(), 0.0);
    for (const Band &band : bands) {
        const std::vector<double> rung = bandPass(hits, band.frequency, band.q);
        const double scale = band.gain * std::sqrt(band.q) / 4;
        for (size_t i = 0; i < out.size(); ++i)
            out[i] += scale * rung[i];
    }
    return out;
}

// A tone made of a few partials that glides up by `rise` over its length.
void addChirp(std::vector<double> &out, double start, double length, double rise,
              const std::vector<std::pair<double, double>> &partials, double fadeIn, double fadeOut) {
    const size_t first = size_t(start * Rate), count = size_t(length * Rate);
    if (out.size() < first + count)
        out.resize(first + count, 0.0);
    std::vector<double> phase(partials.size(), 0.0);
    for (size_t i = 0; i < count; ++i) {
        const double t = double(i) / Rate, p = t / length;
        const double envelope = std::min({1.0, t / fadeIn, (length - t) / fadeOut});
        const double bend = 1 + rise * p * p;
        double value = 0;
        for (size_t j = 0; j < partials.size(); ++j) {
            phase[j] += 2 * Pi * partials[j].first * bend / Rate;
            value += partials[j].second * std::sin(phase[j]);
        }
        out[first + i] += envelope * value;
    }
}

void putLE32(QByteArray &bytes, quint32 value) {
    char raw[4];
    qToLittleEndian(value, raw);
    bytes.append(raw, 4);
}

void putLE16(QByteArray &bytes, quint16 value) {
    char raw[2];
    qToLittleEndian(value, raw);
    bytes.append(raw, 2);
}

} // namespace

QString settingsPath() {
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + "/omatext/settings.ini";
}

QString customSoundPath(const QString &settingsPath) {
    return QFileInfo(settingsPath).dir().filePath("sound.wav");
}

bool soundEnabled(const QString &path) {
    return QSettings(path, QSettings::IniFormat).value("sound", true).toBool();
}

QByteArray pingWav() {
    // A line of teleprinter chatter, a quick flurry, then two rising chirps: the
    // terminal saying a message has come in.
    std::vector<double> mix = chatter({{0.085, 0.8}, {0.075, 0.9}, {0.060, 0.8}, {0.030, 0.9}, {0.035, 1.0},
                                       {0.030, 0.8}, {0.070, 0.9}, {0.025, 0.7}, {0.022, 0.6}, {0.028, 0.75},
                                       {0.025, 0.55}, {0.022, 0.7}, {0.028, 0.6}, {0.025, 0.65}, {0.022, 0.5}},
                                      0.75, 23);
    addChirp(mix, 0.72, 0.22, 0.17, {{700, 0.22}, {1400, 0.08}, {2100, 0.10}, {2800, 0.04}}, 0.004, 0.03);
    addChirp(mix, 0.98, 0.09, 0.15, {{700, 0.18}, {2100, 0.08}}, 0.003, 0.02);

    // Warm saturation, then a 4.2 kHz roll-off for the lo-fi speaker, then level.
    const double smoothing = 1 - std::exp(-2 * Pi * 4200 / Rate);
    double low = 0, peak = 1e-9;
    for (double &sample : mix) {
        low += smoothing * (std::tanh(2.2 * sample) - low);
        sample = low;
        peak = std::max(peak, std::abs(sample));
    }
    QByteArray pcm;
    pcm.reserve(int(mix.size() * 2));
    for (double sample : mix)
        putLE16(pcm, quint16(qint16(std::lround(sample / peak * 0.5 * 32767))));

    QByteArray wav;
    wav.append("RIFF");
    putLE32(wav, quint32(36 + pcm.size()));
    wav.append("WAVEfmt ");
    putLE32(wav, 16);        // fmt chunk size
    putLE16(wav, 1);         // PCM
    putLE16(wav, 1);         // mono
    putLE32(wav, Rate);
    putLE32(wav, Rate * 2);  // bytes per second
    putLE16(wav, 2);         // bytes per frame
    putLE16(wav, 16);        // bits per sample
    wav.append("data");
    putLE32(wav, quint32(pcm.size()));
    wav.append(pcm);
    return wav;
}

void playPing() {
    // Written once per run of the program, so a new build's sound replaces an old one.
    static const QString path = [] {
        const QString directory = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + "/omatext";
        QDir().mkpath(directory);
        const QString file = directory + "/ping.wav";
        QSaveFile out(file);
        if (!out.open(QIODevice::WriteOnly) || out.write(pingWav()) < 0 || !out.commit())
            return QString();
        return file;
    }();
    // Your own sound, if you've put one next to the settings, wins over the built-in one.
    const QString custom = customSoundPath();
    const QString file = QFile::exists(custom) ? custom : path;
    if (file.isEmpty())
        return;
    for (const QString &player : QStringList{"pw-play", "paplay", "aplay"}) {
        if (const QString program = QStandardPaths::findExecutable(player); !program.isEmpty()) {
            const QStringList arguments = player == QLatin1String("aplay") ? QStringList{"-q", file} : QStringList{file};
            QProcess::startDetached(program, arguments);
            return;
        }
    }
}

} // namespace omatext
