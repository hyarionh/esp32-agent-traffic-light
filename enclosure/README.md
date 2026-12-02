# Agent traffic light enclosure

Parametric OpenSCAD model: `agent_light_enclosure.scad` (3 printed parts: body, lid, diffuser).

## OpenSCAD install

- Location: `C:\Program Files\OpenSCAD`
- Version: 2021.01 (the .scad header asks for 2021.01+)
- Executables: `openscad.com` (console, use this for exports) and `openscad.exe` (GUI)
- Not on PATH. Call it by full path from PowerShell:

```powershell
& 'C:\Program Files\OpenSCAD\openscad.com' --version
```

## Export STL files

Run from `c:\work\esp32-agent-traffic-light`. Create the output folder first:

```powershell
New-Item -ItemType Directory -Force enclosure\stl
```

```powershell
& 'C:\Program Files\OpenSCAD\openscad.com' -D 'part="body"' -o enclosure\stl\body.stl enclosure\agent_light_enclosure.scad
& 'C:\Program Files\OpenSCAD\openscad.com' -D 'part="lid"' -o enclosure\stl\lid.stl enclosure\agent_light_enclosure.scad
& 'C:\Program Files\OpenSCAD\openscad.com' -D 'part="diffuser"' -o enclosure\stl\diffuser.stl enclosure\agent_light_enclosure.scad
& 'C:\Program Files\OpenSCAD\openscad.com' -D 'part="all_print"' -o enclosure\stl\all_print.stl enclosure\agent_light_enclosure.scad
```

Valid `part` values: `assembly`, `body`, `lid`, `diffuser`, `all_print` (default). `assembly` is for viewing only, not printing.

## Print settings

Printer: Flashforge Creator Pro, PLA, 0.4 mm nozzle. No supports needed.

- **body** (grey or black): open side up, flat bottom on the bed. 0.2 mm layers, 3 perimeters, 20-30% infill, 3+ top layers.
- **lid** (grey or black): printed upside down (engraved top face on the bed). 0.2 mm layers, 3 perimeters, 20-30% infill.
- **diffuser** (white): lying flat on its large face. 0.1-0.2 mm layers, 100% infill, no fan boost, print slowly. 1.2 mm thick, so every layer is solid.
- `all_print` puts all three parts on one plate (about 181 x 140 mm, fits the 227 x 148 mm bed).
- Hot spots visible on the diffuser: raise `led_gap` in the .scad file.

## Assembly order

1. Optionally self-tap the 4 boss pilot holes with M3 screws.
2. Stand the LED strip on its 10 mm edge in the body channel (LEDs facing front), pigtail at the left end. Feed the 3 wires through the wire slot into the electronics bay.
3. Solder the wires, the 1000 uF capacitor (watch polarity) and the 330 ohm resistor on the data line. The cap sits in the cradle beside the board.
4. Lay the ESP32 on the two end rails, USB connector at the left end in the USB cutout.
5. Drop the white diffuser into the front groove from the top.
6. Fit the lid and fix with 4 x M3 x 10-12 mm countersunk screws.
