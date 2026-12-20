CSO ATMOS CALIBRATION SWEEPS
============================

Measure ANY single speaker of a Dolby Atmos system with REW: the 9 ear-level speakers (L C R, front wides,
surrounds, rear surrounds), the subwoofer (LFE), and every height position (front height, top front,
top middle, top rear, rear height). REW and the OCA sweep videos can't reach the wides and heights this way.

How it works
------------
  - REW plays into a free virtual audio cable (VB-Audio Virtual Cable), on 16 channels, through REW's
    EXCL driver.
  - You pick the speaker in REW itself: REW's Output channel is the speaker, REW's Ref output channel
    is the timing chirp (C).
  - This app takes each of the 16 channels from the cable and plays it, live, on its own speaker, as
    Dolby Atmos over HDMI (Windows "Dolby Atmos for home theater").
  - REW records with your mic as usual. Single measurements and REW's "Sequential channels" mode both
    work, with nothing to set in this app.
  - The page only shows what is happening: which channel carries the sweep and the chirp, a meter for
    every speaker, and a green ring on the speaker that plays.


What is in this folder
----------------------
  index.html                 the page (keep it next to the .exe)
  app\CSOAtmosCalibrationSweeps.cpp  the program's source code
  README.txt, LICENSE.txt


1. Build the program (once, in Visual Studio)
---------------------------------------------
  1. Visual Studio > Create a new project > Console App (C++). Name it CSOAtmosCalibrationSweeps (no spaces).
  2. Replace the code in CSOAtmosCalibrationSweeps.cpp with app\CSOAtmosCalibrationSweeps.cpp from this folder.
  3. At the top, set the configuration to Release and x64.
  4. Project > Properties (for Release | x64):
       - C/C++ > Language > C++ Language Standard: ISO C++17 (or newer)
       - C/C++ > Code Generation > Runtime Library: Multi-threaded (/MT)
     (No other settings: the code itself tells Visual Studio to build it without a console window.)
  5. App icon (optional, but nicer): copy app\CSOAtmosCalibrationSweeps.rc and app\CSOAtmosCalibrationSweeps.ico
     into the project folder, next to CSOAtmosCalibrationSweeps.cpp. In Solution Explorer, right-click
     Resource Files > Add > Existing Item, and pick CSOAtmosCalibrationSweeps.rc.
  6. Build > Build Solution. The program is in x64\Release\CSOAtmosCalibrationSweeps.exe.
  7. Copy CSOAtmosCalibrationSweeps.exe into this folder, next to index.html.


2. Set up Windows and REW (once)
--------------------------------
  1. Install VB-Audio Virtual Cable (free, donationware): https://vb-audio.com/Cable/
       - Unzip the download.
       - Right-click VBCABLE_Setup_x64.exe and choose Run as administrator.
       - Press Install Driver.
       - Restart the PC if asked.
  2. Open the Windows Sound window (any one of these):
       - Windows 10: right-click the speaker icon on the taskbar (bottom right) and choose Sounds.
       - Windows 11: right-click the speaker icon, choose Sound settings, scroll down and click
         More sound settings.
       - Any Windows: press Windows key + R, paste mmsys.cpl into the box and press Enter.
  3. Playback tab:
       - Click your AV RECEIVER and press Set Default (the cable likes to make itself the default).
       - Click the cable (CABLE Input), Properties, Advanced.
       - Check that it says 24 bit, 48000 Hz (usually already set; pick it if not).
       - Leave "Allow applications to take exclusive control" TICKED here. REW's EXCL driver needs it.
       - Right-click CABLE In 16ch and choose Disable. It is not needed.
  4. Recording tab:
       - Click your measurement mic and press Set Default (if it is connected).
       - Click CABLE Output, Properties, Advanced.
       - Untick "Allow applications to take exclusive control of this device".
       - Pick 16 channel, 24 bit, 48000 Hz (Studio Quality).
       - If Windows refuses, quit this app first; Windows won't change it while the app uses the cable.
  5. Dolby Atmos on:
       - Download the Dolby Access app from the Microsoft Store and open it.
       - Select Home Theater and press Set up. If it already says Ready, skip this.
       - Check: open Windows Sound settings and click your AV Receiver.
       - Spatial sound should say Dolby Atmos for home theater.
  6. REW: Preferences > Soundcard:
       - Output device: EXCL: CABLE Input (VB-Audio Virtual Cable).
       - Not EXCL: AV Receiver.
       - Input device: your measurement mic (UMIK-1). Never CABLE Output.
       - Use 48 kHz.
  7. REW's measurement window:
       - Playback: From REW.
       - Timing: Use acoustic timing reference (or no timing reference for quick tests).
       - Ref output: C. REW's timing chirp then plays from the center speaker. Keep it for the whole round.
       - Tick "Prefix with output". REW then names each measurement after its channel.

  REW channel -> speaker:
       L, R, C, LFE   front left, front right, center, subwoofer
       SL, SR         surrounds
       BL, BR         rear surrounds
       Lss, Rss       front wides *
       Ltf, Rtf       front heights / top front   (TFL = FHL)
       Lts, Rts       top middle *
       Ltr, Rtr       rear heights / top rear     (TRL = RHL)
  * placed sound, see "How each speaker is reached".


3. Measure
----------
  1. Turn the AV Receiver volume DOWN.
  2. Unzip the whole zip into a folder first. Don't start the .exe from inside the zip.
     Then double-click CSOAtmosCalibrationSweeps.exe (not index.html). The page opens in your browser.
  3. Wait until the Setup check shows green ticks. Anything red says exactly what to change.
  4. On the page, click the speakers your AV Receiver has. This only colors them in the picture.
  5. The first time: check every speaker.
       - Open REW's Generator and pick pink noise.
       - Set its output to each channel in turn.
       - Check that only that speaker plays (the page shows a green ring on it).
       - Check the front wides and top middle most carefully.
  6. Measure:
       - In REW's measurement window, set Output to the speaker's channel (table above).
       - Press Start. The green ring shows which speaker plays.
       - Repeat for each speaker.
       - Or all in one go: Mode "Sequential channels", tick the channels under Setup, press Start once.
  7. When done: close the tab, or press Quit on the page.
       - Closing the tab quits the app after a few seconds (a page reload doesn't).
       - Set REW's output back to your AV Receiver if you want REW to play directly again.

  To properly measure at reference, follow these steps:
       - AV Receiver main volume: -10 dB. Don't forget to turn it back down once you are done.
       - REW sweep level: -20 dBFS.
       - If your AV Receiver shows an absolute scale (0 to about 98, where high numbers are very loud),
         use this instead of -10 dB:
           Onkyo / Integra / Pioneer: 72
           Denon / Marantz / Yamaha: 70
       - High-end processors (Trinnov, StormAudio and similar): don't follow these numbers blindly.
         Their volume scales and reference points differ, so check your processor's manual.

  The Log button shows what the app is doing, with Copy and Open buttons; the log file is
  %AppData%\CSO Atmos Calibration Sweeps\log.txt.


If something doesn't work
-------------------------
  - Nothing at all: is the AV Receiver muted, or its volume very low?
  - Only L and R ever arrive: REW's output is not on the EXCL driver, or CABLE Output is not on
    16 channels (the Setup check says which).
  - "Another program took the cable": REW is using the cable as its microphone. In REW, set the
    Input device to your mic (or any other input), and untick exclusive control for CABLE Output.
  - "Dolby Atmos is off": see step 5 of the setup.
  - "The AV Receiver's sound was reset": the AV Receiver changed input, turned off, or the screen/TV went
    to sleep. The app reconnects by itself. While measuring, set Windows Settings > System > Power >
    Screen to Never.
  - "The sound was interrupted while measuring ...": measure that speaker again.
  - "Also running: Atmos Room Panner / Atmos Object Player": close it while measuring.
  - With the acoustic timing reference REW must HEAR the chirp: it needs the mic connected.


While REW plays
---------------
  Clock matching: the cable and the AV Receiver run on slightly different clocks. The app measures both
  and reads REW's sound at exactly the matching speed (a high-quality resampler, flat to 20 kHz), so it
  never skips or pauses. While REW plays, the speed stays fixed. Give it about 30 s after starting before
  you measure; the Setup check shows "measuring" until then. REW's "Clock adjustment" should then stay
  steady (only the real difference between the cable and your mic), not jump into the thousands.
  The app also softens REW starting and stopping (a short fade in after total silence, and just before
  it), to take out the click the cable can make. The chirp and the sweep themselves are not touched.


How each speaker is reached
---------------------------
  - L, C, R, Ls, Rs, Lrs, Rrs and LFE: Windows' fixed channels. The sound goes to that channel only.
  - Heights: Windows has one fixed channel pair for the front of the ceiling (TFL, TFR) and one for the
    back (TRL, TRR). Your AV Receiver plays them on whichever height speakers you assigned:
      front heights or top front  (TFL = FHL)
      rear heights or top rear    (TRL = RHL)
    Tested: this is clean. (Sent as a placed sound instead, a front height leaked a little into L.)
  - Front wides and top middle: Windows has no fixed channel for these, so the app sends a sound placed
    exactly on that speaker's spot. Check once with REW's generator that only that speaker plays.


Credits
-------
By CSOCSO (youtube.com/@CSOCSO). MIT License. Not made by, or connected to, Dolby or REW.
