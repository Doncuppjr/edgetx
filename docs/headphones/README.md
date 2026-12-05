# EdgeTX Bluetooth on the TX15

The **tx15-anchor-headphones** firmware includes the Bluetooth tool.
In **Radio Setup → Hardware → Serial Ports**, set the AUX port where
Anchor is connected to **Bluetooth module**. This TX15 build offers
AUX1 (UART5), AUX2 (USART3), and AUX3 (UART4). Only one AUX port can
hold the Bluetooth assignment. Earlier configurations keep Bluetooth
on AUX3 unless its old setting was **None**.

Restart the radio after changing the Bluetooth assignment. At startup
EdgeTX reserves the selected port before initializing GPS and other AUX
devices. The Bluetooth driver then opens the reserved port at the factory
baud when the enabled Bluetooth role starts. It negotiates the operating
baud with Anchor. The module-enable line on AUX3 is used only for AUX3.
On AUX1 or AUX2, Bluetooth controls the port's switched supply.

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
- Keep the model's trainer mode set to **Master Bluetooth** to discover and
  select a trainer or tracker. The baud defaults to 1 Mbaud with a 115200
  fallback for this role. The tool shows the active rate.
- In **Headphones**, choose **Scan**, then **Connect** and **Play test cue**.
  **Scan** can replace a stale saved receiver, and **Cancel** stops an active
  search or connection attempt. The current Anchor protocol supports one
  selected speaker receiver.

This audio path uses the selected AUX port at 1 Mbaud with a Bluetooth master
trainer model and an active trainer or tracker link. Use the matching
[Anchor and nice!nano firmware](https://github.com/Doncuppjr/anchor/actions).

The radio saves the selected receiver and remote volume on its SD card.
Disconnect suspends automatic reconnect for the current session. The
internal speaker turns off while the receiver is ready and comes back
after 20 seconds without receiver readiness.

For local builds, set `-DPCB=TX15 -DBLUETOOTH=ON
-DUART4_POSE_AUDIO_BENCH=ON`.
