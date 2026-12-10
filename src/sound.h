#pragma once

// The ping a new text makes: teleprinter chatter ending in two rising
// chirps, like a 70s sci-fi ship's computer, synthesized
// here so the app stays one binary with no sound files or Qt Multimedia.
// It plays through PipeWire (pw-play), falling back to paplay or aplay.

#include <QByteArray>
#include <QString>

namespace omatext {

// Where Omatext keeps its own settings, shared by the window and the daemon.
QString settingsPath();
// Whether texts make a sound: Settings > Sound, on unless turned off.
bool soundEnabled(const QString &settingsPath = omatext::settingsPath());

// A WAV file of your own to play instead: sound.wav beside settings.ini
// (~/.config/omatext/sound.wav). Used when it exists.
QString customSoundPath(const QString &settingsPath = omatext::settingsPath());

// The ping as a complete 16-bit mono WAV file.
QByteArray pingWav();
// Plays the ping without waiting for it; quietly does nothing without a player.
void playPing();

} // namespace omatext
