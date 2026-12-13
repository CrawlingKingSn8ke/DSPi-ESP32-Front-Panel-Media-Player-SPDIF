# DSPi ESP32 Front Panel — Media Player S/PDIF v1.6.0

## New since v1.5.1

- **DSPi v1.1.7-beta3 compatibility.** Panel volume, inputs, presets, output routing, input/output EQ, crossovers, effects, meters and Spectrum work through beta3's paged UART interface. Preset and input changes made in Console can also be shown on the panel.
- **Windows Console and DSPi Link.** Windows Console v1.1.7-beta3 can connect to a compatible beta3 DSPi through the ESP32 bridge on the local network.
- **Bluetooth Now Playing on Pico 2 W.** The panel shows the phone's track details and elapsed time when reported, with vinyl artwork and Previous, Play/Pause and Next on the encoder or BLE remote. Phone volume changes show the full-screen User Volume card.
- **Pico Wireless.** View Pico Wi-Fi and Bluetooth status and toggle Pico Wi-Fi from the panel. Beta3 hardware status includes PWM output types where configured. Use Console for Bluetooth setup, Wi-Fi provisioning, and changes to beta3 hardware pins and clocks.

To pair Bluetooth, select the Pico's **USB** connection in Console, open **Settings → Connectivity → Bluetooth**, enable Bluetooth Input, Discoverable and Connectable, and click **Apply**. Select **Bluetooth** as the DSPi source, then pair from the phone. On the ESP, open **System → Pico Wireless → Bluetooth Audio → Now Playing** or cycle past the analogue VU screen.

The ESP and Pico are updated separately. For the new features, use **ESP v1.6.0** with **DSPi v1.1.7-beta3** and **Windows Console v1.1.7-beta3**. The Pico must be a **Pico 2 W** for Bluetooth and Pico Wi-Fi.

## Downloads

- `DSPi-ESP32-Front-Panel-v1.6.0-OTA.bin` — existing panels: **System → WiFi → Transfer/Update**.
- `DSPi-ESP32-Front-Panel-v1.6.0-Full.bin` — 16 MB image for USB installation or recovery at `0x0`. Never upload it through OTA.
- `DSPi-ESP32-Front-Panel-v1.6.0-Source.zip` — release source, build scripts, menu documentation and bundled dependency licences.
- `SHA256SUMS-v1.6.0.txt` — checksums for the three downloads.

Stop DSPi Link and network playback before updating. OTA preserves saved settings and BLE pairings. After the update restarts, disconnect all power for 10 seconds before using SD playback. This update does not install or modify DSPi firmware.
