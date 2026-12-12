# FH2_AutovistaLayer 0.5.1

**Author** · suderek22

FH2_AutovistaLayer brings showroom geometry into Forza Horizon 2 free roam alongside LOD0. Depending on the car, that can include detailed engines, engine bays, hood liners, trunk interiors, and pedals.

<img width="960" height="540" alt="Zrzut ekranu 2026-11-22 205232" src="https://github.com/user-attachments/assets/f10ff630-1158-4c33-bf35-49e9af91f598" />
<img width="960" height="540" alt="Zrzut ekranu 2026-11-22 205509" src="https://github.com/user-attachments/assets/83164449-8232-4807-a50d-8fa026d2676d" />
<img width="960" height="700" alt="Zrzut ekranu 2026-11-22 200139" src="https://github.com/user-attachments/assets/3576b835-55d0-4c33-811a-d4bb1f338698" />

## How it works

The DLL detects LODS geometry as the game loads each car and makes it available at LOD0. When a showroom part has a matching stock counterpart, the mod can suppress the stock part at LOD0 to avoid overlap. It uses the car's existing assets, including assets supplied by other mods, and ships as a single DLL.

## Car inclusions and exclusions

AutoVistaLayer skips LOD changes for car assets supplied through the platform's `fh2-cars` folder by default. To enable the standard behavior for a pack car, find its assigned ID in `fh2-mods\platform-car-ids.txt`. Add it to `fh2-mods\FH2_AutovistaLayer_include.txt`, one numeric ID per line, then restart FH2. The mod creates the inclusion list on first launch. Lines starting with `#` are comments.

Starting in 0.5.1, prefix an ID with `-` to skip LOD changes for that car. For example, `-1607` excludes car 1607. Negative entries use the game's car catalog, so they also work for stock cars and cars added by FH2 Mod Platform or Extra Options. A negative entry takes precedence if the same ID is listed both ways. Cars that share a media name also share the exclusion. Restart FH2 after editing the list.

## 0.4.0 Autoshow preview

Autoshow preview is enabled by default. To switch it on or off in game, open **Mods → Your Mods → FH2_AutovistaLayer → Autoshow preview**. Restart the game to apply the change.

The setting is saved in `fh2-mods\FH2_AutovistaLayer.ini`. Use `Preview=0` to switch it off manually.

```ini
[Autoshow]
Preview=1
```

After choosing the car and its colour, the final purchase preview requests LOD0 with the available showroom geometry. Press **Y** to Explode and press **Y** again to Implode.
The same toggle is available in the Garage's **View Car** screen. The Autoshow setting applies to the purchase preview.

## Changes in 0.4.1

- Added **Y · Explode** to Garage inspection.
- Updated the Traditional Chinese, Czech, Spanish (Spain), Spanish (Mexico), and Hungarian Explode labels on FH2 Mod Platform 2.9.1.
- Retained the Ferrari Enzo's engine-bay lining when rendering the detailed engine.

## Changes in 0.3.3

- Suppressed the McLaren P1's flat `EngineBay_a_LOD0` mesh in gameplay.

## Changes in 0.3.2

- Improved replacement of flat engine-bay meshes, including on the Corvette ZR1, Acura RSX Type-S and VW Baja Bug.
- Retained stock floors, panels and liners where showroom parts only add hardware or labels. This includes the Toyota 2000GT floor and trunk interior.
- Restored the exterior draw flag on the Audi RS 6 Avant engine.
- Added a persistent **Debug log** setting. Off logs one line per car per session. On enables per-part diagnostics.

## Requirements

- Forza Horizon 2 running in Azimuth. Verified with Azimuth 1.0.4 and FH2 Mod Platform 2.9.1.
- Set **Car Detail** to **Ultra** in Azimuth to use LOD0 in gameplay.

## Installation

1. Close FH2 and Azimuth.
2. Copy `FH2_AutovistaLayer.dll` to the `fh2-mods` folder beside `azimuth.exe`.
3. Launch FH2. The mod takes effect automatically whenever a car renders at LOD0.

To uninstall, move the DLL out of `fh2-mods` while Azimuth is closed.

FH2 Mod Platform checks GitHub Releases for newer versions and shows update
status in the Mods menu. [AutovistaLayer releases](https://github.com/suderek22/FH2_AutovistaLayer/releases)

## Known issues

- The LaFerrari front-panel rendering issue remains open.
- Some cars are missing LODS parts, so the available showroom detail varies by car.
- Results for opted-in custom cars depend on the LODS geometry supplied by the pack.
