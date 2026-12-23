"""Writes mel_reference.f32: 12 frames x 128 bands of float32.

The input signal is the one test_audio.cpp generates; the transform is
torchaudio with the parameters of beat_this' LogMelSpect.

    pip install torch torchaudio && python make_mel_reference.py
"""
import pathlib

import numpy as np
import torch
import torchaudio

FRAMES = 12
t = np.arange(441 * (FRAMES - 1)) / 22050.0
x = (0.4 * np.sin(2 * np.pi * 80 * t)
     + 0.2 * np.sin(2 * np.pi * 1000 * t * (1 + 2 * t))
     + 0.1 * np.sin(2 * np.pi * 7000 * t) * np.exp(-20 * t)).astype(np.float32)

mel = torchaudio.transforms.MelSpectrogram(
    sample_rate=22050, n_fft=1024, hop_length=441, f_min=30, f_max=11000,
    n_mels=128, mel_scale="slaney", normalized="frame_length", power=1)
reference = torch.log1p(1000 * mel(torch.from_numpy(x))).T.contiguous().numpy()
assert reference.shape == (FRAMES, 128)
reference.astype("<f4").tofile(pathlib.Path(__file__).with_name("mel_reference.f32"))
