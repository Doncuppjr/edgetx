# EdgeTX Headphones on the TX15

Use the **tx15-anchor-headphones** GitHub Actions artifact for a TX15 with
Anchor connected to UART4. Flash the UF2 with the EdgeTX bootloader, then
copy the included `SCRIPTS/TOOLS` folder to the radio SD card. The matching
Anchor and nice!nano speaker firmware are built by the
[Anchor workflow](https://github.com/Doncuppjr/anchor/actions).

Enable Bluetooth Trainer and select a model with Master Bluetooth trainer
configured. Connect the trainer link. Open **SYS → Tools → EdgeTX
Headphones**, scan for the speaker, then choose **Connect**. The app
shows speaker readiness, lets you set remote volume, and can play a test
cue.

The radio saves the selected speaker and remote volume on the SD card
and reconnects at startup. Give a few seconds for a new setting to
write before cutting power. **Disconnect** suspends reconnect for the
current session. When the receiver is ready the internal speaker is
turned off. If readiness is lost for 20 seconds, the internal speaker
comes back.

For local builds, use `-DPCB=TX15 -DBLUETOOTH=ON
-DUART4_POSE_AUDIO_BENCH=ON`. The audio route needs the 1 Mbaud UART4 link.
A tracker using legacy trainer frames can still use the trainer link.
