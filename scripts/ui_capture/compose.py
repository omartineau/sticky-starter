#!/usr/bin/env python3
"""Compose a device-first walkthrough from the headless firmware captures.

Requires Pillow and ffmpeg. Never reads the live bridge or physical device.
Uses one unscaled 480 x 800 firmware frame per slide, with captions outside it.
"""

import argparse
import json
import shutil
import subprocess
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

SIZE = (1200, 900)
PAPER = "#f4f3ed"
INK = "#24281f"
MUTED = "#59604f"
ACCENT = "#dce8b3"


def font(size, bold=False):
    filename = "Arial Bold.ttf" if bold else "Arial.ttf"
    candidates = [
        Path("/System/Library/Fonts/Supplemental") / filename,
        Path("/usr/share/fonts/truetype/dejavu")
        / ("DejaVuSans-Bold.ttf" if bold else "DejaVuSans.ttf"),
    ]
    for path in candidates:
        if path.exists():
            return ImageFont.truetype(str(path), size)
    raise SystemExit("Install Arial or DejaVu Sans to render captions.")


# duration, source frame, chapter, heading, body, explanatory footer, tap marker
# Markers are explanatory overlays, not a feature of the physical display.
SCENES = [
    (3.4, "01-tasks", "01 / TASKS", "Your day,\nin view.",
     "Tasks, priorities and due dates.\nA quiet place to focus.",
     "Touch controls + physical buttons", None),
    (0.6, "01-tasks", "01 / TASKS", "Tap.\nDone.",
     "Complete a task on the device.\nQueue the change for your server.",
     "Task actions use the real firmware handler", (41, 180)),
    (3, "02-task-done", "01 / TASKS", "Tap.\nDone.",
     "Complete a task on the device.\nQueue the change for your server.",
     "Task actions use the real firmware handler", None),
    (2.4, "03-offline", "02 / OFFLINE", "No Wi-Fi?\nKeep going.",
     "Your latest data stays readable.\nTask changes work locally.",
     "Queued actions sync after reconnecting", None),
    (0.6, "03-offline", "02 / OFFLINE", "No Wi-Fi?\nKeep going.",
     "Your latest data stays readable.\nTask changes work locally.",
     "Queued actions sync after reconnecting", (41, 180)),
    (3, "04-offline-done", "02 / OFFLINE", "No Wi-Fi?\nKeep going.",
     "Your latest data stays readable.\nTask changes work locally.",
     "Queued actions sync after reconnecting", None),
    (5, "06-agenda", "03 / AGENDA", "See what\ncomes next.",
     "Today's events. Your next meeting.\nBrowse the days ahead.",
     "Google Calendar: add a server integration", None),
    (2.4, "07-inbox", "04 / INBOX", "Keep ideas\nclose.",
     "Read notes from your service.\nTap a note to open it.",
     "Sample notes are fictional, not transcripts", None),
    (2.6, "08-note", "04 / INBOX", "Keep ideas\nclose.",
     "Read notes from your service.\nTap a note to open it.",
     "Sample notes are fictional, not transcripts", None),
    (1, "09-dictation", "05 / VOICE NOTES", "Hold.\nSpeak.\nRelease.",
     "Capture an idea with the top button.\nRelease to save the recording.",
     "Recording state is simulated in this video", None),
    (1, "10-dictation", "05 / VOICE NOTES", "Hold.\nSpeak.\nRelease.",
     "Capture an idea with the top button.\nRelease to save the recording.",
     "Recording state is simulated in this video", None),
    (1, "11-dictation", "05 / VOICE NOTES", "Hold.\nSpeak.\nRelease.",
     "Capture an idea with the top button.\nRelease to save the recording.",
     "Recording state is simulated in this video", None),
    (3, "12-voice-queued", "05 / VOICE NOTES", "Saved now.\nSent later.",
     "The Inbox shows pending dictations.\nAudio uploads can resume.",
     "Audio → text → note: build this on your server", None),
    (2.4, "13-meeting", "06 / MEETINGS", "Set a time.\nRecord.",
     "Choose a recording duration.\nStop early or use the time limit.",
     "Summaries and transcription are extensions", None),
    (2.6, "14-meeting-recording", "06 / MEETINGS", "Set a time.\nRecord.",
     "Choose a recording duration.\nStop early or use the time limit.",
     "Recording state is simulated in this video", None),
    (2, "15-meeting-background", "06 / MEETINGS", "Keep using\nyour Sticky.",
     "Recording continues while you\nbrowse tasks and other screens.",
     "The REC indicator stays in the header", None),
    (4, "16-sleep", "07 / SLEEP", "A screen\nthat stays.",
     "Sleep switches off Wi-Fi and touch.\nThe e-paper keeps your information.",
     "Automatic sleep · periodic sync · button wake", None),
    (4, "18-sleep-card", "07 / SLEEP", "Make the\nidle screen\nuseful.",
     "Keep a contact card on display.\nOr choose your screen or a picture.",
     "Sleep behavior is included in the firmware", None),
    (3.4, "20-wifi", "08 / SETUP", "Then,\nconnect it.",
     "Add Wi-Fi from your phone.\nSet your own server address.",
     "Example network and credentials only", None),
    (3.6, "21-pairing", "08 / SETUP", "Pair with\nyour server.",
     "Enter the device code in\nthe bridge dashboard.",
     "A demo bridge is included", None),
    (4, "22-menu", "09 / MAKE IT YOURS", "Your tool.\nYour service.",
     "Reuse the device foundations.\nBuild your own provider and screens.",
     "Firmware + Python demo server · MIT", None),
]


def slide(source, chapter, heading, body, footer, marker):
    canvas = Image.new("RGB", SIZE, PAPER)
    draw = ImageDraw.Draw(canvas)
    draw.rounded_rectangle((56, 44, 94, 82), radius=9, fill=INK)
    draw.line((66, 57, 84, 57), fill=PAPER, width=3)
    draw.line((66, 67, 78, 67), fill=PAPER, width=3)
    draw.text((108, 48), "sticky starter", font=font(29, True), fill=INK)
    draw.text((56, 176), chapter, font=font(20, True), fill=MUTED)
    draw.multiline_text((52, 225), heading, font=font(65, True), fill=INK, spacing=0)
    draw.multiline_text((56, 476), body, font=font(27), fill=INK, spacing=12)
    draw.rounded_rectangle((56, 630, 592, 706), radius=12, fill=ACCENT)
    # This line is deliberately concise and outside the firmware image.
    footer_font = font(21)
    if draw.textbbox((0, 0), footer, font=footer_font)[2] > 508:
        raise ValueError(f"Footer too wide: {footer}")
    draw.text((72, 656), footer, font=footer_font, fill=INK)
    draw.text((56, 790), "Actual firmware UI · demo fixtures", font=font(20, True), fill=INK)
    draw.text((56, 821), "Computer-rendered · not physical device footage", font=font(19), fill=MUTED)
    draw.rounded_rectangle((644, 36, 1155, 867), radius=20, fill=INK)
    frame = Image.open(source).convert("RGB")
    if frame.size != (480, 800):
        raise ValueError("Expected the native 480 × 800 firmware frame")
    canvas.paste(frame, (660, 52))
    if marker:
        x, y = marker[0] + 660, marker[1] + 52
        draw.ellipse((x - 26, y - 26, x + 26, y + 26), outline="#c45432", width=5)
    return canvas


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("frames", type=Path)
    parser.add_argument("output", type=Path, help="temporary directory for composed slides and video")
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    timeline = []
    manifest = []
    elapsed = 0
    for index, (duration, source, chapter, heading, body, footer, marker) in enumerate(SCENES):
        file = args.output / f"slide-{index:02}.png"
        slide(args.frames / f"{source}.pgm", chapter, heading, body, footer, marker).save(file)
        # Relative paths are generated by us, without shell interpolation.
        timeline.extend([f"file '{file.name}'", f"duration {duration}"])
        manifest.append({"start": round(elapsed, 2), "duration": duration, "frame": source, "chapter": chapter})
        elapsed += duration
    timeline.append(f"file 'slide-{len(SCENES) - 1:02}.png'")
    (args.output / "timeline.txt").write_text("\n".join(timeline) + "\n")
    (args.output / "timeline.json").write_text(json.dumps(manifest, indent=2) + "\n")
    ffmpeg = shutil.which("ffmpeg")
    if not ffmpeg:
        raise SystemExit("ffmpeg is required")
    subprocess.run([ffmpeg, "-hide_banner", "-loglevel", "warning", "-y", "-f", "concat", "-safe", "1",
                    "-i", "timeline.txt", "-t", str(elapsed), "-vf", "fps=10", "-c:v", "libx264",
                    "-crf", "18", "-preset", "slow", "-pix_fmt", "yuv420p", "-movflags", "+faststart",
                    "demo.mp4"], cwd=args.output, check=True)
    subprocess.run([ffmpeg, "-hide_banner", "-loglevel", "warning", "-y", "-f", "concat", "-safe", "1",
                    "-i", "timeline.txt", "-t", str(elapsed),
                    "-filter_complex", "fps=5,split[a][b];[a]palettegen=stats_mode=diff[p];[b][p]paletteuse=dither=none",
                    "-loop", "0", "demo.gif"], cwd=args.output, check=True)
    print(f"Created {elapsed:g}s walkthrough at {SIZE[0]} × {SIZE[1]} in {args.output}")


if __name__ == "__main__":
    main()
