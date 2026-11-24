# Fetches the ESP32-S3 model files this bench embeds, from Espressif's esp-dl
# repository at the version matching the library bundled with the Arduino core
# (see versions.txt in framework-arduinoespressif32-esp32s3-libs: esp-dl 3.3.11).
# Models are MIT licensed (Espressif Systems). They are not committed here.
$tag = "v3.3.11"
$base = "https://raw.githubusercontent.com/espressif/esp-dl/$tag/models"
$files = @(
  "human_face_detect/models/s3/human_face_detect_msr_s8_v1.espdl",
  "human_face_detect/models/s3/human_face_detect_mnp_s8_v1.espdl",
  "human_face_detect/models/s3/espdet_pico_224_224_face.espdl",
  "pedestrian_detect/models/s3/pedestrian_detect_pico_s8_v1.espdl",
  "hand_detect/models/s3/espdet_pico_224_224_hand.espdl"
)
foreach ($f in $files) {
  $name = Split-Path $f -Leaf
  Write-Host "fetching $name"
  Invoke-WebRequest -Uri "$base/$f" -OutFile (Join-Path $PSScriptRoot $name)
}
