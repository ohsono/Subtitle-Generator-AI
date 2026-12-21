#pragma once
#include <QList>
#include <QString>
#include <QtGlobal>

// A part of the audio, in samples. start is included, end is not.
struct AudioSpan {
  qint64 start = 0;
  qint64 end = 0;
};

// Cuts long audio into pieces, and finds text that a model repeated.
// The Cohere models of transcribe.cpp cut audio into pieces of up to 35 s.
// On some audio (music, noise, sounds that are not words) Cohere repeats one
// token until the limit of 512 tokens, and the words of that piece are lost.
// With pieces of 15 s this occurs less, and the app can do a looped piece
// again with voice activity detection (VAD). See TranscriptionEngine.
namespace AudioPieces {

// Cuts pcm into pieces of at most maxSeconds. Audio of maxSeconds or less is
// one piece. Each cut is at the start of the quietest window of
// windowSamples in the last searchSeconds of the piece. This is the rule of
// the Cohere chunker in transcribe.cpp, with a shorter piece.
QList<AudioSpan> split(const float *pcm, qint64 nSamples,
                       int sampleRate = 16000, double maxSeconds = 15.0,
                       double searchSeconds = 3.0, int windowSamples = 1600);

// The number of characters (spaces not counted) in runs where a unit of 1 to
// 8 characters comes 8 or more times in a row.
int repeatedLength(const QString &text);

// True when the text has 40 or more repeated characters: the model looped.
bool isLoop(const QString &text);

} // namespace AudioPieces
