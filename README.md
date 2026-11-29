# Sketchbox

An M5Stack recorder for musical sketches. It listens on a line input,
records whatever is played to a WAV file on the SD card, and uploads it to
Dropbox.

Runs on an M5Stack Fire (or Basic in mono) with the Module Audio.

## Build

```sh
pio run -e fire -t upload   # flash the Fire
pio test -e native          # tests, no device
pio run -e sim              # screen simulator
```

Wi-Fi and Dropbox are set up from the device: SETUP → WI-FI.

## License

MIT
