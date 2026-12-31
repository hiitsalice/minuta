# Minuta

<img src="docs/gallery/Logo.png" alt="Minuta logo" width="200">

Minuta is a minimal, aesthetic-focused personal fork of [CrossPoint 1.5](https://github.com/crosspoint-reader/crosspoint-reader), designed exclusively for the original XTEINK X4.

Inspired by the firmware [Casper](https://github.com/tweakerinc/casper), I realised that I wanted something simple, dedicated solely to reading. However, it still had to feel pretty, at least according to my taste. I wanted every screen and layout to feel cohesive, with a visual design that I could genuinely enjoy using. That was the idea behind this project.

I am particularly fond of the whimsical aesthetics of old English gardens and forests, which is where the concept began to take shape. I imagined simple, cute little woodland creatures (represented by the characters you see on the Sleep and Boot screens) who take great care in keeping themselves presentable. Minuta is much the same. It should feel simple, yet pretty enough that I enjoy every moment of using it.

I am extremely meticulous about how every pixel lines up, so I spent a considerable amount of time refining the overall appearance of the firmware. Most of my changes to the original firmware were aesthetic, but I also introduced some mechanical adjustments and removed features that did not align with Minuta's identity. Ultimately, these decisions were entirely based on my personal preferences.

I feel that words alone cannot fully convey what Minuta is. I encourage you to take a look at the Gallery below and experience the firmware for yourself.

As you are reading this, Minuta will no longer receive any future updates. Only its final and complete release remains available for download. I would like this to be considered the one and only version of Minuta.

Finally, thank you for all the support you have given me since Minuta was first introduced around five months ago. I genuinely appreciate it, as it has helped me bring this little personal UI design project to completion. Have a lovely day!

## Features and Limitations

- Simple and lightweight
- Curated screen layouts across firmware
- Limited personalisation and customisation
- **English-only** interface
- **EPUB-only** support
- Only compatible with the original **XTEINK X4**
- Safe flashing of other firmware from SD card
- **No reading statistics or reading goals**
- Cute logos on default Sleep and Boot screens :)
- Randomised messages when sleeping or booting
- Two exclusive home screen themes: **Solum** & **Quartum**
- Collapsible Main Menu and Reader Menu
- Immediate page-turning in reader
- Consistent text justification throughout reader by default
- **No anti-aliasing or embedded styles**
- Young Serif as reader font
- Steinem as system and dictionary font
- **No built-in font browser** for downloading additional fonts
- Fixed Reader Status Bar layout, featuring Book Progress Bar and Chapter Page Count
- Auto-turn with interval bar in reader, measured in seconds per page
- Improved endnote system
- Library and Recent Books
- Simple button remapping interface for front and side buttons
- Wireless file transfer via network, hotspot, or Calibre Wireless
- Built-in reader tools: Dictionary, Highlight, and Screenshot
- Improved and unified dictionary interface for selected English StarDict dictionaries
- Low battery warning screen that encourages you to charge your device
- **No Show Page As QR, Sunlight Fading Fix, OPDS Browser, or KOReader Sync**
- Numerous hidden HOLD actions; see Controls > Hidden Features for more information
- **No further updates** (this is the final release)

### Solum

A single-cover-per-screen theme that offers a calm and focused look. You can toggle between all your recent books.

<img src="docs/gallery/Home/Solum/Solum.gif" alt="Solum theme" width="200">

### Quartum

A four-cover theme that offers a cosy and playful look, displaying up to four of your most recent books.

<img src="docs/gallery/Home/Quartum/Quartum.gif" alt="Quartum theme" width="200">

### Dictionary

The recommended dictionary sets with improved interfaces are listed below, in order of recommendation:

1. [Reader-Dict](https://raw.githubusercontent.com/uxjulia/crossink-assets/main/dictionaries/English/Reader-Dict.zip)
2. [WordWeb](https://raw.githubusercontent.com/uxjulia/crossink-assets/main/dictionaries/English/WordWeb.zip)
3. [Oxford English](https://raw.githubusercontent.com/uxjulia/crossink-assets/main/dictionaries/English/Oxford%20English.zip)
4. [Cambridge](https://raw.githubusercontent.com/uxjulia/crossink-assets/main/dictionaries/English/Cambridge.zip)

Download your preferred dictionary set, unzip it, and copy the extracted folder into the `.dictionaries` folder on your SD card.

## Installation

Download `minuta.bin` [here](https://github.com/hiitsalice/minuta/releases/latest/download/minuta.bin) and flash it using **SD Card Firmware Update** on your XTEINK X4.

Please back up any important files on your SD card before updating.

This firmware has been tested on my own USB-locked XTEINK X4.

## Gallery

<table>
  <tr>
    <td width="16%"><img src="docs/gallery/Home/Sleep/Sleep%20Message_3.png" alt="Sleep Message_3"></td>
    <td width="16%"><img src="docs/gallery/Home/Sleep/Sleep%20Screen.png" alt="Sleep Screen"></td>
    <td width="16%"><img src="docs/gallery/Home/Boot/Boot%20Message_3.png" alt="Boot Message_3"></td>
    <td width="16%"><img src="docs/gallery/Home/Boot/Boot%20Screen.png" alt="Boot Screen"></td>
    <td width="16%"><img src="docs/gallery/Home/Quartum/Quartum_1.png" alt="Quartum_1"></td>
    <td width="16%"><img src="docs/gallery/Home/Solum/Solum_1.png" alt="Solum_1"></td>
  </tr>
  <tr>
    <td width="16%"><img src="docs/gallery/Reader/Reader.png" alt="Reader"></td>
    <td width="16%"><img src="docs/gallery/Reader/Reader_With%20Image.png" alt="Reader_With Image"></td>
    <td width="16%"><img src="docs/gallery/Reader/Reader_Auto-Turn.png" alt="Reader_Auto-Turn"></td>
    <td width="16%"><img src="docs/gallery/Reader/Dictionary/Dictionary_Picker.png" alt="Dictionary_Picker"></td>
    <td width="16%"><img src="docs/gallery/Reader/Dictionary/Dictionary_Oxford%20English.png" alt="Dictionary_Oxford English"></td>
    <td width="16%"><img src="docs/gallery/Reader/End%20Of%20Book.png" alt="End Of Book"></td>
  </tr>
  <tr>
    <td width="16%"><img src="docs/gallery/Reader%20Menu/Reader%20Menu.png" alt="Reader Menu"></td>
    <td width="16%"><img src="docs/gallery/Reader%20Menu/Reader%20Display.png" alt="Reader Display"></td>
    <td width="16%"><img src="docs/gallery/Reader%20Menu/Chapter%20Select/Chapter%20Select_With%20Chapters.png" alt="Chapter Select_With Chapters"></td>
    <td width="16%"><img src="docs/gallery/Reader%20Menu/Highlight/Highlight_Picker.png" alt="Highlight_Picker"></td>
    <td width="16%"><img src="docs/gallery/Reader%20Menu/Highlight/Highlight_Marker.png" alt="Highlight_Marker"></td>
    <td width="16%"><img src="docs/gallery/Reader%20Menu/Highlight/Highlight_With%20Highlights.png" alt="Highlight_With Highlights"></td>
  </tr>
  <tr>
    <td width="16%"><img src="docs/gallery/Reader/Reader_Screenshot.png" alt="Reader_Screenshot"></td>
    <td width="16%"><img src="docs/gallery/Reader%20Menu/Go%20To%20Percent.png" alt="Go To Percent"></td>
    <td width="16%"><img src="docs/gallery/Reader%20Menu/Endnotes/Endnotes_Reference.png" alt="Endnotes_Reference"></td>
    <td width="16%"><img src="docs/gallery/Reader%20Menu/Endnotes/Endnotes_To%20Endnote.png" alt="Endnotes_To Endnote"></td>
    <td width="16%"><img src="docs/gallery/Reader%20Menu/Endnotes/Endnotes_Endnote%20List.png" alt="Endnotes_Endnote List"></td>
    <td width="16%"><img src="docs/gallery/Reader%20Menu/Endnotes/Endnotes_To%20Reference.png" alt="Endnotes_To Reference"></td>
  </tr>
  <tr>
    <td width="16%"><img src="docs/gallery/Main%20Menu/Main%20Menu.png" alt="Main Menu"></td>
    <td width="16%"><img src="docs/gallery/Main%20Menu/Time%20To%20Sleep.png" alt="Time To Sleep"></td>
    <td width="16%"><img src="docs/gallery/Main%20Menu/Remap%20Buttons.png" alt="Remap Buttons"></td>
    <td width="16%"><img src="docs/gallery/Main%20Menu/Wi-Fi/Wi-Fi%20Networks.png" alt="Wi-Fi Networks"></td>
    <td width="16%"><img src="docs/gallery/Main%20Menu/Hidden%20Features/Hidden%20Features_1.png" alt="Hidden Features_1"></td>
    <td width="16%"><img src="docs/gallery/Main%20Menu/Hidden%20Features/Hidden%20Features_2.png" alt="Hidden Features_2"></td>
  </tr>
  <tr>
    <td width="16%"><img src="docs/gallery/Main%20Menu/SD%20Card%20Firmware%20Update/SD_Update%20Prompt.png" alt="SD_Update Prompt"></td>
    <td width="16%"><img src="docs/gallery/Main%20Menu/SD%20Card%20Firmware%20Update/SD_Progress.png" alt="SD_Progress"></td>
    <td width="16%"><img src="docs/gallery/Main%20Menu/Calibre%20Wireless/Calibre_Received.png" alt="Calibre_Received"></td>
    <td width="16%"><img src="docs/gallery/Main%20Menu/File%20Transfer/File%20Transfer.png" alt="File Transfer"></td>
    <td width="16%"><img src="docs/gallery/Main%20Menu/File%20Transfer/Network%20Mode.png" alt="Network Mode"></td>
    <td width="16%"><img src="docs/gallery/Main%20Menu/File%20Transfer/Hotspot%20Mode.png" alt="Hotspot Mode"></td>
  </tr>
  <tr>
    <td width="16%"><img src="docs/gallery/Main%20Menu/Library/Library_With%20Books.png" alt="Library_With Books"></td>
    <td width="16%"><img src="docs/gallery/Main%20Menu/Library/Firmware%20Picker_With%20.bin.png" alt="Firmware Picker_With .bin"></td>
    <td width="16%"><img src="docs/gallery/Main%20Menu/Recent%20Book%28s%29/Recent_With%20Books.png" alt="Recent_With Books"></td>
    <td width="16%"><img src="docs/gallery/Main%20Menu/Image/Image.png" alt="Image"></td>
    <td width="16%"><img src="docs/gallery/Main%20Menu/Clear%20Cache/Clear%20Cache_Prompt.png" alt="Clear Cache_Prompt"></td>
    <td width="16%"><img src="docs/gallery/Main%20Menu/Clear%20Cache/Clear%20Cache_Cleared.png" alt="Clear Cache_Cleared"></td>
  </tr>
  <tr>
    <td width="16%"><img src="docs/gallery/Misc/Unsupported%20Format.png" alt="Unsupported Format"></td>
    <td width="16%"><img src="docs/gallery/Misc/Low%20Battery.png" alt="Low Battery"></td>
    <td width="16%"><img src="docs/gallery/Misc/Keyboard/Keyboard_Regular.png" alt="Keyboard_Regular"></td>
    <td width="16%"><img src="docs/gallery/Misc/Keyboard/Keyboard_Regular_Cursor.png" alt="Keyboard_Regular_Cursor"></td>
    <td width="16%"><img src="docs/gallery/Misc/Keyboard/Keyboard_Password_Cursor_Hidden.png" alt="Keyboard_Password_Cursor_Hidden"></td>
    <td width="16%"><img src="docs/gallery/Misc/Keyboard/Keyboard_Password_Cursor_Shown.png" alt="Keyboard_Password_Cursor_Shown"></td>
  </tr>
</table>
