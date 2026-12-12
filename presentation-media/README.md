# Presentation media

[`capstone_color_demo.mp4`](capstone_color_demo.mp4) is the COLOR slide clip from `Capstone_Final.mp4`, encoded as H.264 for both Pis. Each Pi reads the same file path from its `config/link.conf`.

## RFID field

Download [`field_L2.rfb.gz`](https://github.com/CaedmonSwanson/Grandmasters_Capstone/releases/download/v1.0.0/field_L2.rfb.gz) on the Pi 5. From the repository root, decompress it to the path the RFID slides load.

```sh
mkdir -p demo_phase2_RPI5/visual_lab/assets/rfid_bake
gzip -t field_L2.rfb.gz && \
  gzip -dc field_L2.rfb.gz > demo_phase2_RPI5/visual_lab/assets/rfid_bake/field_L2.rfb
```

The source for the field generator is [`rfid_bake.c`](../demo_phase2_RPI5/tools/rfid_bake.c). To regenerate the bake, run `make -C demo_phase2_RPI5 bake` after building the Pi 5 project.
