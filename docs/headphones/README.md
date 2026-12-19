# EdgeTX Bluetooth, tracking and audio

The **tx15-anchor-headphones** and **tx16smk3-anchor-bluetooth** CI artifacts include the Bluetooth tool. In **Radio Setup → Hardware → Serial Ports**, assign the compatible AUX port wired to Anchor as **Bluetooth module**. The current Mk3 reference uses AUX2 (USART3). The original TX15 reference uses AUX3 (UART4). Only one port can hold the Bluetooth assignment. Check the board and connector definition for the selected port.

Restart the radio after changing the Bluetooth assignment. At startup
EdgeTX reserves the selected port before initializing GPS and other AUX
devices. The Bluetooth driver then opens the reserved port at the factory
baud when the enabled Bluetooth role starts. Matching builds query Anchor's capabilities at 57,600 baud and select the fastest verified mutual UART rate. The module-enable and switched supply follow the selected port definition. The current Mk3/nRF54L15 bench runs at 4 Mbaud. The original TX15/nRF52840 path uses its lower negotiated speeds.

Any AUX port free of Bluetooth can be assigned to GPS, including AUX3
when Anchor is elsewhere. The ports need matching UART logic levels,
a common ground, and power for each device. Other EdgeTX radio targets
keep their existing port definitions and Bluetooth routing.

Open **SYS → Tools → Bluetooth** for module settings, baud, trainer or
tracker discovery and headphones. The settings and module update controls
are also here. The older EdgeTX Headphones Lua tool can be removed from
`/SCRIPTS/TOOLS` once you have the firmware with the built-in tool.

- **Trainer** accepts legacy channel frames. **Head tracker** accepts pose
  frames. **Auto** accepts both and preserves the previous behavior.
- Use a Bluetooth trainer mode for legacy trainer channels. Current builds can expose tracking as independent mixer inputs. The Bluetooth tool shows the active negotiated UART rate and has the matching recovery path for older modules.
- In **Headphones**, choose **Scan**, then **Connect** and **Play test cue**.
  **Scan** can replace a stale saved receiver, and **Cancel** stops an active
  search or connection attempt. The current Anchor protocol supports one
  selected speaker receiver.

Use the matching [Anchor and nice!nano firmware](https://github.com/Doncuppjr/anchor/actions) for the separate speaker receiver. Direct LE Audio headset support depends on the headset and firmware. RIO offers a separate phone audio path that plays radio cues alongside phone media.

The radio saves the selected receiver and remote volume on its SD card.
Disconnect suspends automatic reconnect for the current session. The
internal speaker turns off while the receiver is ready and comes back
after 20 seconds without receiver readiness.

For local builds, set `-DPCB=TX15 -DBLUETOOTH=ON
-DUART4_POSE_AUDIO_BENCH=ON`.

[Current Mk3 bench and original TX15 setup](../demos/TX15-ANCHOR-YACHT-PIPELINE.md)
