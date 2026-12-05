# Demo video and screenshots

These are captures of the actual local browser application with fictional data. The walkthrough pairs a simulated device client through the real API, completes a task, verifies that the next device sync includes it, edits the contact card, and shows the sleep-picture and recording controls.

**[Watch the MP4](demo.mp4)** · **[Open the looping GIF](demo.gif)**

![Sticky Starter browser walkthrough](demo.gif)

The video is about 24 seconds long. The MP4 is 1080 pixels wide; the looping GIF is 960 pixels wide at 8 frames per second (about 2 MB). Captions identify the steps without covering the application. This is a browser walkthrough, not footage of the physical e-paper display. Showing the recording controls does not demonstrate a microphone capture or transcription.

## Tasks, agenda and notes

The live preview reads the same provider as the Sticky. Completing a task changes the provider state returned by the device API.

![Tasks, agenda and notes](live-demo.png)

![A completed task in the live demo](task-completed.png)

## Contact card

The example card is editable from the dashboard. All names, organizations and addresses shown here are fictional examples.

![Contact card editor](contact-card.png)

## Sleep pictures and recordings

The starter includes image upload controls and an audio library. Add your own processing integration if you need transcription or other application-specific behavior.

![Sleep-picture upload and recording controls](pictures-and-audio.png)

## Full dashboard

![Full local demo dashboard with a simulated device](dashboard.png)

## Recreate the walkthrough

1. Run the bridge with the default demo provider and a fresh, private `STICKY_DATA_DIR`.
2. Open `/settings` and choose **Open dashboard**.
3. Run `python scripts/demo_client.py --url http://localhost:8090` and enter its pairing code in the dashboard. The client exercises the real pairing, action and synchronization endpoints.
4. Open **Open live demo**, toggle a task, then visit the contact card, sleep pictures and recordings sections.
5. Record the browser at 1280 × 960 and export an MP4 and a looping GIF. Use only fictional data and exclude cookies, tokens, network credentials and physical-device identifiers from public captures.

These media were captured on 2026-12-05 using the v0.1.0 application. The simulated client in the screenshots is named `demo-sticky`.
