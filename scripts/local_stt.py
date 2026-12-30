# Copyright 2026 Nathan Crews
# Original Author: Nathan Crews
# SPDX-License-Identifier: Apache-2.0
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#     http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.

"""Offline local Whisper speech-to-text helper for DAZ AI Host."""

from __future__ import annotations

import os
import sys
import wave
from pathlib import Path

import numpy as np


def load_pcm16_mono(wav_path: str) -> np.ndarray:
    with wave.open(wav_path, "rb") as wf:
        frames = wf.readframes(wf.getnframes())
        audio = np.frombuffer(frames, dtype=np.int16).astype(np.float32) / 32768.0
        channels = wf.getnchannels()
        if channels > 1:
            audio = audio.reshape(-1, channels).mean(axis=1)
        return audio


def resolve_bundled_model_dir(model_name: str, cache_dir: Path) -> Path | None:
    candidates: list[Path] = []
    env_dir = os.environ.get("SKETCH2POSE_WHISPER_DIR", "").strip()
    if env_dir:
        candidates.append(Path(env_dir))
    candidates.append(Path(__file__).resolve().parent.parent / "models" / "whisper" / model_name)
    candidates.append(Path(r"C:\Program Files\Pelogic\Sketch2Pose\models\whisper") / model_name)
    candidates.append(cache_dir / model_name)
    for candidate in candidates:
        if (candidate / "model.bin").is_file() and (candidate / "config.json").is_file():
            return candidate
    return None


def main() -> int:
    if len(sys.argv) < 2:
        print("Usage: local_stt.py <wav_path> [model_name]", file=sys.stderr)
        return 2

    wav_path = sys.argv[1]
    model_name = sys.argv[2] if len(sys.argv) > 2 else "base.en"

    local_app = os.environ.get("LOCALAPPDATA", "")
    cache_dir = (
        Path(local_app) / "Sketch2Pose" / "models" / "whisper"
        if local_app
        else Path.home() / ".sketch2pose" / "models" / "whisper"
    )
    cache_dir.mkdir(parents=True, exist_ok=True)

    audio = load_pcm16_mono(wav_path)
    if audio.size == 0:
        print("")
        return 0

    from faster_whisper import WhisperModel

    bundled_dir = resolve_bundled_model_dir(model_name, cache_dir)
    if bundled_dir is not None:
        model = WhisperModel(
            str(bundled_dir),
            device="cpu",
            compute_type="int8",
            local_files_only=True,
        )
    else:
        model = WhisperModel(
            model_name,
            device="cpu",
            compute_type="int8",
            download_root=str(cache_dir),
        )
    segments, _ = model.transcribe(
        audio,
        beam_size=1,
        vad_filter=True,
        initial_prompt="DAZ Studio, Genesis 9, pose, figure, arm, elbow, hand, head, camera, zoom, render.",
    )
    text = " ".join(seg.text.strip() for seg in segments if seg.text and seg.text.strip())
    print(text.strip())
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
