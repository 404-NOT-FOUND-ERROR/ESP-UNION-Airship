"""Prepare the one installed track. Input: 16 kHz mono signed 16-bit WAV.

No input generates the original 12-second 'Cloud Walk' demo melody.
The encoder takes raw PCM and emits LE16-prefixed 60 ms Opus packets.
"""
import argparse
import array
import math
from pathlib import Path
import subprocess
import tempfile
import wave


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--encoder', type=Path, required=True)
    parser.add_argument('--wav', type=Path)
    parser.add_argument('--preview', type=Path)
    args = parser.parse_args()
    if args.wav:
        with wave.open(str(args.wav), 'rb') as wav:
            if (wav.getnchannels(), wav.getsampwidth(), wav.getframerate()) != (1, 2, 16000):
                parser.error('Convert to 16 kHz mono 16-bit PCM WAV first.')
            pcm = wav.readframes(wav.getnframes())
    else:
        notes = [64, 67, 69, 67, 64, 62, 60, 62, 64, 67, 71, 69,
                 67, 64, 62, 60, 64, 67, 69, 72, 71, 67, 64, 60]
        samples = array.array('h')
        for i in range(192000):
            t = i / 16000
            age = t % .5
            frequency = 440 * 2 ** ((notes[int(t / .5)] - 69) / 12)
            envelope = min(age / .012, 1) * math.exp(-age * 7)
            edge = min(t / .08, (12 - t) / .15, 1)
            samples.append(round(7500 * edge * envelope * (math.sin(2 * math.pi * frequency * age)
                + .2 * math.sin(4 * math.pi * frequency * age))))
        pcm = samples.tobytes()
    if not 1600 <= len(pcm) <= 16000 * 2 * 30:
        parser.error('Track must be 0.05 to 30 seconds.')
    with tempfile.TemporaryDirectory(prefix='airboat-track-') as temporary:
        source, encoded = Path(temporary) / 'track.pcm', Path(temporary) / 'track.opusframes'
        source.write_bytes(pcm)
        subprocess.run([str(args.encoder.resolve()), str(source), str(encoded)], check=True)
        data = encoded.read_bytes()
    if len(data) > 48000:
        parser.error('Compressed track exceeds the 48 KB application budget; shorten it.')
    offset = frames = 0
    while offset < len(data):
        size = int.from_bytes(data[offset:offset + 2], 'little')
        if not 0 < size <= 1275 or offset + 2 + size > len(data):
            parser.error('Invalid encoder output.')
        offset += 2 + size
        frames += 1
    target = Path(__file__).resolve().parents[1] / 'components/app_audio/private/local_track.inc'
    text = '/* Installed mono 16 kHz Opus; LE16 lengths, 60 ms packets. */\n'
    text += '#define LOCAL_TRACK_SAMPLES %dU\n' % (len(pcm) // 2)
    text += 'static const uint8_t local_track[] = {\n'
    text += '\n'.join('    ' + ', '.join('0x%02x' % b for b in data[i:i + 16]) + ','
                      for i in range(0, len(data), 16)) + '\n};\n'
    target.write_text(text, encoding='utf-8')
    if args.preview:
        with wave.open(str(args.preview), 'wb') as wav:
            wav.setparams((1, 2, 16000, 0, 'NONE', 'not compressed'))
            wav.writeframes(pcm)
    print(f'{frames} packets, {frames * 60} ms, {len(data)} bytes: {target}')


if __name__ == '__main__':
    main()
