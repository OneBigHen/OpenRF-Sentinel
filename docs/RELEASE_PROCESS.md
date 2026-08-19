# Release process

`VERSION` is the product source of truth. PlatformIO injects it into the
firmware build, and the Explorer service reports the same value. A release tag
must be exactly `v$(cat VERSION)`.

Before a tag or deployment:

1. run the host Python, C++, JavaScript, source, and secret checks from
   `.github/workflows/ci.yml`;
2. build `esp32dev` and record the resulting source SHA and firmware checksum;
3. preserve a device backup outside the repository;
4. verify the live Sentinel build identity, radio profile, and trusted MQTT
   state before any OTA;
5. complete the labeled Back Door, Side Door, and Front Door corpus plus
   physical transition/soak checks.

Generated `serve/*.bin` files are ignored and are not release source. Firmware
artifacts belong in a tagged release attachment or an explicitly archived
artifact store with a checksum and source SHA.

The current branch may continue software work with only the Side Door as a
development fixture, but that does not satisfy the final release gate.
