# Device walkthrough and screenshots

**[Watch the MP4](demo.mp4)** · **[Open the looping GIF](demo.gif)**

![Tasks, offline use, agenda, Inbox, voice capture, meetings and sleep on the Sticky firmware UI](demo.gif)

The 55-second walkthrough starts with what you use on the device. Each frame keeps the full **480 × 800 display at native size**, inside a 1200 × 900 composition with large English captions. The GIF is about 450 KB; the MP4 is about 685 KB. Both are silent. Device labels are currently French.

| Time | What to look at |
| --- | --- |
| 00:00 | Tasks, priorities and a tap to complete |
| 00:07 | Cached tasks and a local action while offline |
| 00:13 | Agenda, current event and upcoming events |
| 00:18 | Inbox and note detail |
| 00:23 | Hold-to-dictate, release-to-save and pending audio |
| 00:29 | Timed meeting recording and the background REC indicator |
| 00:36 | Sleep screen and contact card with last-sync / battery band |
| 00:44 | Wi-Fi setup and server pairing |
| 00:51 | Menu and extension possibilities |

## What these captures demonstrate

These are **the actual LVGL firmware screens, rendered on a computer**, using the same `screens.cpp`, fonts, icons, model and task-action code as the device. They are not a browser reconstruction or camera footage of a physical Sticky. Hardware state, network state, clock, battery percentage and recordings are deterministic demo fixtures. A colored ring marks a tap in the video; it is an explanatory overlay, not part of the firmware.

Task taps invoke the real LVGL event handler and update the real local action queue. This does not test flash persistence or network delivery: the capture process substitutes in-memory storage and performs no network or microphone operations. Recording timers illustrate UI states rather than a live audio session. Physical e-paper refresh speed and ghosting are not reproduced.

The sample notes are not transcripts. **Google Calendar, speech-to-text, meeting summaries and audio-to-Inbox processing require your own Mac / server integration.** See [what runs where](../extending.md#what-runs-where). The video does not measure battery life; the [README's estimate](../../README.md#on-the-sticky) comes from the maintainer's informal use without recording.

## Device screenshots

Click any image for the full native-resolution capture. All names, notes, networks, pairing codes and contact details are fictional.

| Tasks | Agenda |
| --- | --- |
| [![Tasks](device-tasks.png)](device-tasks.png) | [![Agenda](device-agenda.png)](device-agenda.png) |

| Dictation | Timed meeting |
| --- | --- |
| [![Voice dictation](device-dictation.png)](device-dictation.png) | [![Meeting recording](device-meeting.png)](device-meeting.png) |

| Pending voice note in the Inbox | Sleep |
| --- | --- |
| [![Pending voice note](device-voice-queued.png)](device-voice-queued.png) | [![Sleep with the task list retained](device-sleep.png)](device-sleep.png) |

Additional captures: [completed task](device-task-done.png), [offline task action](device-offline.png), [Inbox](device-inbox.png), [note detail](device-note.png), [contact card during sleep](device-card.png), [menu](device-menu.png), [settings](device-settings.png), [Wi-Fi setup](device-wifi.png), [pairing](device-pairing.png), [captioned overview](device-overview.png).

## Server dashboard, after the device

The original browser recording remains available as a **[separate dashboard walkthrough](bridge-demo.mp4)**. It shows pairing a simulated device client through the real bridge API, completing a task, editing a contact card, and the picture / recording controls. It does not show the device screen or a microphone capture.

![Browser task, agenda and note preview](live-demo.png)

Other browser captures: [completed task](task-completed.png), [contact card editor](contact-card.png), [pictures and audio](pictures-and-audio.png), [full dashboard](dashboard.png). The browser client is named `demo-sticky`; it has no connection to a personal account or a physical device identity.

## Recreate the device media

The sources are in [scripts/ui_capture](../../scripts/ui_capture/README.md). Build the native capture tool, run it to export the firmware frames, then compose the video and GIF. No connected hardware, live bridge, Wi-Fi credentials or personal data are needed. The capture tool does not alter the firmware installed on a Sticky.

These media were generated on 2026-12-05 from the v0.1.0 device UI with a fixed fictional date and sample state. See [hardware validation](../flashing.md#validation-status) for checks actually performed on a physical device.
