"""Pack stock XMenu startup PCM and the four Deluxe browser cues."""
import argparse
import hashlib
import zlib
import struct
import subprocess
from pathlib import Path

# Python 3.13+ uses the audioop-lts package for this module.
import audioop

def encode(path, rate):
    pcm = subprocess.check_output(['ffmpeg', '-v', 'error', '-i', str(path),
                                   '-ac','1','-ar',str(rate),'-f','s16le','-'])
    # DS starts with a signed predictor, index zero, and low nibble first.
    # Keep whole words, including the final sample, in the hardware length.
    rest = pcm[2:]
    packed, _ = audioop.lin2adpcm(rest + bytes(-len(rest)%16), 2, (struct.unpack('<h',pcm[:2])[0],0))
    return pcm[:2]+bytes(2)+bytes((x>>4)|((x&15)<<4) for x in packed)

def startup(path):
    # XMenu's first selection requests 0x5ebf bytes. The ARM7 uses whole words.
    pcm=path.read_bytes()[0x35540:0x35540+(0x5ebf & ~3)]
    if hashlib.sha256(pcm).hexdigest() != "afca08bf1b4461419a39c488da6ce8ce45f0383f131f0e1f9cd8f9c3c0b7e96a":
        raise ValueError("Unrecognized XMenu startup sample")
    stream=zlib.compress(pcm,9)
    return stream+bytes(-len(stream)%4)

def build(folder, boot, rate):
    clips=[boot]+[encode(folder/(name+'.wav'),rate) for name in ['select','back','launch','wrong']]
    offsets=[28]
    for clip in clips:
        offsets.append(offsets[-1]+len(clip))
    return struct.pack('<7I',rate,*offsets)+b''.join(clips)

if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('wav_dir',type=Path)
    parser.add_argument('xmenu',type=Path)
    args=parser.parse_args()
    boot=startup(args.xmenu)
    dest=Path(__file__).resolve().parents[1]/'arm9/audio'
    dest.mkdir(exist_ok=True)
    for mode,rate in [('ds',14000),('dsi',24000)]:
        (dest/('menu_'+mode+'.bin')).write_bytes(build(args.wav_dir,boot,rate))
