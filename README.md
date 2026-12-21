# CSO Atmos Calibration Sweeps

## ⬇️ [Download CSO-Atmos-Calibration-Sweeps.zip](https://github.com/CSOCSO-FL/CSO-Atmos-Calibration-Sweeps/releases/latest/download/CSO-Atmos-Calibration-Sweeps.zip)

The zip has the ready-made **CSOAtmosCalibrationSweeps.exe**, the page (index.html), README.txt and LICENSE.txt.

---

Play REW measurement sweeps to **any single speaker** of a Dolby Atmos system: the front wides and every height position included, which REW and the OCA sweep files can't reach.

You can also use the Generator with this and level match speakers!

## How it works

- REW plays into VB-Audio Virtual Cable on 16 channels (REW's EXCL driver).
- You pick the speaker in REW: **Output** = the speaker's channel, **Ref output** = C for the timing chirp.
- This app plays each channel live on its own speaker through Windows "Dolby Atmos for home theater".
- Single measurements and REW's Sequential channels mode both work.
- The page shows which channel carries the sweep and the chirp, a meter for every speaker, and a green ring on the speaker that plays.

## Start

- Download the zip above and unzip the whole zip into a folder. Don't start the .exe from inside the zip.
- Keep CSOAtmosCalibrationSweeps.exe and index.html in the same folder.
- Double-click the .exe. The page opens in your browser.
- Follow "How to set up (once)" on the page, or README.txt.

## Needs

- Windows with Dolby Access (Dolby Atmos for home theater) and an Atmos AV Receiver over HDMI.
- VB-Audio Virtual Cable (free): https://vb-audio.com/Cable/
- REW with a measurement mic.

## REW channel → speaker

| REW channel | Speaker |
|---|---|
| L, R, C, LFE | Front left, front right, center, subwoofer |
| SL, SR | Surrounds |
| BL, BR | Rear surrounds |
| Lss, Rss | Front wides * |
| Ltf, Rtf | Front heights / top front (TFL = FHL) |
| Lts, Rts | Top middle * |
| Ltr, Rtr | Rear heights / top rear (TRL = RHL) |

\* Placed sound: Windows has no fixed channel for these. Check once with REW's generator that only that speaker plays.

---

CSO Atmos Calibration Sweeps by CSOCSO, [youtube.com/@CSOCSO](https://www.youtube.com/@CSOCSO). MIT License. Not made by, or connected to, Dolby or REW.
