# Vision: the LED panel as a communication object

The product idea, its principles and the open decisions. What exists today is in [README.md](README.md), open technical work in [TODO.md](TODO.md).

## The idea

The panel is a physical presence on someone's wall. It glows softly, shows the time, runs an animation. It is ambient, not intrusive.

One person can send it one of eight pre-defined images from anywhere in the world. They open a URL, pick a symbol, tap send, and the panel changes. That's it.

Think of it as a notification that bypasses every app, lock screen and notification center. A heart appears on the wall. A sun. A lightning bolt. No sound, no vibration, no reply expected. Just light, in a shape, that means something between two people.

It is closer to a signal fire than to a messaging app. The limit of eight images is intentional: it forces a vocabulary that the people involved agree on.

**Use cases:**
- Couple: send a heart from across the city, just because
- Parent and child: a sun every morning means "I'm up, all good"
- For yourself: an ambient display for weather, mood, status
- Office: a symbol that says "in flow, don't interrupt"

The panel can be a gift. The giver sets it up and hands it over, the recipient plugs it in. From then on the giver can send signals. The recipient can only watch, or press the button.

## Principles

1. **Every dependency removed is a problem prevented.** Start from zero and add only what is necessary.
2. **The eight-image limit is a feature.** Scarcity creates meaning. Don't expand the vocabulary just because you can.
3. **The panel works offline.** Clock, animations and button need no network or service.
4. **Firmware updates should be rare after v1.0.** Prefer changes on the server over reflashing.
5. **The giver sets it up, the recipient just receives.** One person takes the complexity so the other doesn't have to.
6. **Build the thing that exists, not the thing you imagine.** The Obegränsad is a constrained, beautiful object. Design with the constraints.

**What it is not:** no text, no two-way communication, no delivery receipts. Not a smart home dashboard. Not a product with network effects: one panel, one person. Not a replacement for phone notifications.

## The eight images

| ID | Image | Intended signal |
|---:|---|---|
| 0 | Clock | default, no signal |
| 1 | Heart | Thinking of you |
| 2 | Smiley | Good day / hello |
| 3 | Sun | Morning / bright energy |
| 4 | Cloud | Moody, but okay |
| 5 | Lightning | Energized / heads up |
| 6 | Battery | Fully charged / I've got this |
| 7 | reserved | open, perhaps agreed per pair |

These are the ids of the product idea. The ids the panel uses today are different, see the README.

## From today's panel to the product

Today the panel polls one Cloudflare Worker every 2 seconds, and anyone with the URL can change the picture. The Worker also serves the bitmaps, so new images need no reflash, and it has a pixel editor with the real LED spacing.

Missing for the product:

- **One sender, one panel.** A token per pairing, checked by the service. The Worker has an optional `TOKEN`, currently unused.
- **A sender page** with only the eight images, opened through a link that contains the token. No login.
- **Rate limits.** In the service against abuse (N per hour, answer 429), and on the device as a safety net (at least 60 seconds between images).
- **Holding an image** until the next one arrives or the button is pressed. The Worker can already do this (`ttl: 0`), but images expire by default.
- **Setup by the giver**, documented.

### Polling or MQTT

The original plan was MQTT: the service publishes to `panels/{device_id}/command`, the panel subscribes and checks the token. That gives instant delivery and scales to many panels, but needs a broker.

Polling is what works now: about 1 second of delay on average and no broker. One panel uses 43,200 of the 100,000 free Worker requests per day, so a third panel would need another plan. TLS is a problem either way, because handshakes have crashed the ESP8266 (`components/worker_sync/NOTES.md`).

## Open decisions

- **Getting the panel onto the recipient's WiFi.** For the MVP, the giver enters the credentials beforehand. Later perhaps the fallback hotspot, which works but confuses people, or Improv over Bluetooth, which needs an ESP32.
- **Fixed or changeable vocabulary.** The technical reason for a fixed set is gone, since the Worker serves the images. What remains is the product question.
- **Replies or blocking senders.** Deferred. The MVP is one-directional by design.
- **Which chip.** The ESP8266 does more than expected, including grey levels. An ESP32 would add Bluetooth setup and room for TLS.

## Next steps

1. Token and rate limit in the Worker.
2. Sender page with the eight images.
3. Let one other person use it, then decide about MQTT.
