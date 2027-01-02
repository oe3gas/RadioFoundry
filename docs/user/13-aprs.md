<!-- SPDX-License-Identifier: MIT -->

# APRS

APRS (Automatic Packet Reporting System) shares your position with other amateur stations and maps such as aprs.fi.
The radio sends APRS two ways:

- **On FM**: as 1200 baud AFSK packets on the APRS frequency of your region. The radio leaves your channel for about
  a second, sends, and comes back.
- **Over DMR**: as a position report to an APRS gateway ID (BrandMeister's 310999 by default; it works from any master, but your own master's MCC plus 999 is recommended, for example 204999). This works on DMR
  channels. BrandMeister forwards Motorola (LRRP) and Hytera position reports to APRS, so keep the default LRRP format
  (not UDT). A radio that already saved APRS settings keeps its stored ID: run `aprs set dmr_dst 310999` (US) or
  `aprs set dmr_dst <MCC>999`. The position appears on APRS-IS as your callsign with the SSID from your BrandMeister
  profile (aprs.fi may take a minute to show it).

Not every radio does both. Some send only, some can't send APRS on FM yet, and a build can leave APRS out for flash
room. The [Radio reference](23-radios.md) lists them and says where APRS is verified.

## Before you start

- You need an amateur radio license. APRS sends only on amateur frequencies, and the radio refuses others.
- Your callsign is the first word of the radio name (Settings > My radio, or the codeplug's radio name). Without a
  valid callsign nothing is sent, and the APRS page says why.
- Sending is off until you turn it on. "Send position now" works at any time.

## The APRS page

Press **OK**, **6** (Tools), **8** (APRS). The top of the page shows your callsign, the APRS
frequency, your position and its source, and when the next beacon goes out. If the radio can't send, it says why.

| Row | What it does |
|---|---|
| Send position now | One position at once |
| Automatic beacons | On: positions go out by themselves (see Triggers) |
| Frequency | Your region: N America 144.390, Europe 144.800, Australia 145.175, New Zealand 144.575, Japan 144.660, China 144.640 MHz, or Custom. Press OK to step through them. After China, the radio asks for a custom frequency: type the digits (145570 for 145.570 MHz) and press OK. Press OK without typing to keep the custom frequency you set before. Back takes back a digit, then cancels. You can also set the frequency in the Codeplug Editor's APRS table (TX MHz); the radio takes the new frequency at start-up and whenever a codeplug is written. The first time the radio reads a codeplug frequency, after installing or updating the firmware, the radio keeps its own frequency. To use the codeplug frequency, choose that frequency here |
| Power | As channel: APRS transmits at the radio's current power level. Or pick a level of its own, for example a low one for a nearby digipeater. Dimmed on radios that can't send APRS over the air |
| Path | How far digipeaters pass your packets on: None, WIDE1-1, WIDE1-1,WIDE2-1 (the default), WIDE2-1 or WIDE2-2. See Path below. Dimmed on radios that can't send APRS over the air |
| Interval | How often: Off, 1, 2, 5, 10 or 30 minutes |
| SmartBeaconing | More often when you move fast, at once after a turn, rarely when you stand still |
| Send via | AFSK (on FM), DMR, or both |
| KISS on USB | The radio works as a KISS TNC for APRS programs on the computer |
| Packet TNC | In builds that have it: the radio passes every packet between the computer and the air, for packet radio connections. See [Packet radio](#packet-radio-with-a-computer) below |
| Stations heard | Stations the radio heard (radios that can receive APRS), newest first. A station that sent its position shows how far away and which way it was from yours, when the radio has a position too; the age on that row is then the age of that position. Other rows show when the station was last heard. Objects and items a station sends don't count as its position, and a position more than a day old is dropped. Select one and choose Message to fill its callsign |
| SSID | The number after your callsign (`N0ABC-9`): 0 to 15, 7 by default. **OK** steps up, holding **OK** steps down; 0 sends the callsign alone. See SSID below. Dimmed on radios that can't send APRS over the air |

A firmware built with only one way to send APRS shows only the rows for it. With APRS over DMR only there is no
Frequency, Power, Path, Send via, Stations heard or SSID, and KISS on USB is called NMEA on USB (the computer can still give
the radio its position).

The symbol, comment and the DMR destination are set with the debug tool for now
(`tools/rfoundry_debug.py aprs set ...`), later with qdmr.

With dual watch on, positions over DMR go out on the selected channel. A position that comes due while the radio
listens on the other channel waits up to 30 seconds for the radio to return.

## Station details

Open **Stations heard**, select a callsign, and press **OK**. **Message** is first; press OK again to open a message
addressed to that station. The selection stays on the same callsign when incoming packets reorder the heard list.

Scroll with **Up / Down** to see distance and direction (when both positions are known), when the station was heard,
**Direct** or **Via digipeater**, and the position's age if it differs from the last packet's age. Speed in km/h and
course appear only when known for the retained position. The remaining rows show the symbol's table and code,
the retained comment or status, and the packet count. The radio retains at most 23 text characters plus the end
marker; longer comments are incomplete. No digipeater name is retained.

If the station leaves the heard list, the page says **No longer in list**. You can still choose Message to address
that callsign.

## Path

The path says how many digipeater hops a packet may take on FM. Each **WIDEn-N** entry allows N more hops. Press
**OK** on Path to step to the next choice.

| Path | Hops | Use it |
|---|---|---|
| None | 0 | Only stations that hear you directly (an iGate nearby) |
| WIDE1-1 | 1 | A fill-in digipeater or one wide digipeater |
| WIDE1-1,WIDE2-1 | 2 | Mobile and handheld use in most of North America and Europe (the default) |
| WIDE2-1 | 1 | Fixed stations that reach a wide digipeater directly |
| WIDE2-2 | 2 | Sparse areas; skips fill-in digipeaters |

More hops mean more copies on a busy frequency. Use the fewest that reach an iGate. The path doesn't apply to
positions sent over DMR.

The path is also in the codeplug's first APRS configuration, which qdmr edits. A change on the radio is written
there too, and a codeplug written with a different path changes the radio's. Whichever changed last is used.

## SSID

The SSID tells your stations apart on APRS: a mobile and a handheld with the same callsign need different ones
(commonly 9 for a mobile, 7 for a handheld). It applies to packets sent on FM; positions sent over DMR carry the SSID
set for your ID at BrandMeister.

Like the path, the SSID is also in the codeplug's first APRS configuration. Set it on the APRS page or in the
codeplug: a change on the radio is written to the codeplug, and a codeplug written with a different SSID changes the
radio's. Whichever changed last is used. Only the first APRS configuration counts. After a firmware update, a codeplug
SSID of 0 is not taken the first time: the radio keeps its own (7 by default). To send without an SSID, set 0 on the
radio.

## Receiving

On radios that can receive APRS, the radio decodes packets while you listen on the APRS frequency. Make a channel on
the frequency shown in **Frequency** on the APRS page (your region's, 144.390 MHz in North America) in FM, or tune
the VFO there, and leave the radio on it. If the packets are sent on another frequency, set **Frequency** to Custom
and enter it first. Heard
stations go into **Stations heard**, messages to your callsign appear in **Messages** and are acknowledged, and the digipeater (if you
turned it on) passes packets on. Messages from internet stations (an APRS messaging service, for example) reach you
through a nearby iGate. They appear under the sender's callsign, and the acknowledgment goes back to that sender.

When a message arrives, a banner ("APRS message from &lt;callsign&gt;") appears on the home screen for about 8 seconds.
The home screen's last-activity area also shows the sender's callsign and how long ago the message came in, in place
of the usual "Last activity Xm ago".

- It listens only on the APRS frequency, in FM, and the tuned frequency must equal the APRS **Frequency** exactly.
  On other FM channels nothing is decoded.
- The volume knob doesn't matter: a radio turned all the way down still decodes.
- On a radio that decodes only what opens the squelch ([Radio reference](23-radios.md)), a packet must be strong enough to open it. Keep the squelch at its usual level, not tight.
- Battery saving pauses while the radio listens for APRS: a sleeping receiver misses packets.
- Receiving is on by default. Turn it off with `tools/rfoundry_debug.py aprs set rx 0` (FM only).
- **Mute APRS audio** (the APRS page, above SSID): the speaker stays off on the APRS frequency, so packets and
  noise there aren't heard and don't turn the backlight on; decoding, Stations heard and the green LED go on. Hold
  the monitor key to listen anyway. Other channels play as usual.

On a DMR channel, a DMR APRS position another radio sends (some makes send it as an NMEA position) also goes into
**Stations heard**, whoever it is addressed to: usually the APRS gateway, as on FM every station heard is listed. It
is listed under the sender's callsign when its DMR ID is in the radio's DMR ID database, else under the DMR ID. This
works whatever the receive setting. **Stations heard** shows the station and when it was heard, not its position.

## Triggers

Automatic beacons go out at the interval, or with SmartBeaconing by speed and turns. Never more often than every
30 seconds. The radio waits for a clear APRS frequency before it sends, and gives up after 10 seconds. Pressing PTT
always wins: an APRS transmission in progress stops and your channel comes back.

An FM beacon can interrupt dual watch. It always sends on the APRS frequency you set, then dual watch resumes on the
channel it was listening to. A or B selection still controls where PTT transmits; it does not choose the beacon
frequency. A zone or VFO scan delays the beacon until the scan stops.

## Position

The position comes from:

- **GPS**: on radios that have one ([Radio reference](23-radios.md)).
- **Computer**: NMEA from a GPS on the computer, sent over USB by `tools/aprs_gate.py --nmea <GPS port>` (KISS on USB
  must be on).
- **Fixed**: a position you enter.

Auto takes a fresh GPS position, else the computer's, else the fixed one.

APRS, DMR calls and replies to location requests (LRRP) use the same position. Choose the source under
**Settings > Location > Position source**. Firmware without GPS support skips GPS in this list and omits
**Tools > Position**. You can still enter a fixed position or use a computer that supplies one.

To enter a fixed position, follow these steps.

1. Open Settings > Location > Fixed position, select Latitude and press OK. The value opens for editing.
2. Type the degrees with the digits, decimal places included: `3`,`3`,`7`,`4`,`9`,`0` is 33.7490. The decimal point is
   already there. Longitude has three places before the point: 84.3880 is `8`,`4`,`3`,`8`,`8`,`0` (the radio puts the
   leading 0 in for you), and 122.4194 is `1`,`2`,`2`,`4`,`1`,`9`,`4`. For 10 to 19 degrees, type the 0 yourself.
3. Press Up or Down (or turn the knob) to switch between N and S, or E and W. West longitudes are W.
4. Press OK to save. Places you didn't type count as zeros. BACK removes the last digit; with nothing typed it closes
   the value unchanged.

Four decimal places put you within about 11 m. You can also type "latitude" or "fixed" on Home to find the page.

## GPS status

**Tools > Position** shows what the radio's GPS is doing, on four pages. Press Up or Down (or turn the knob) for the
next page, or press 1 to 4. On a radio with a tall screen, Status also shows the grid locator and degrees, minutes and
seconds, so there are three pages.

| Page | What it shows |
|---|---|
| 1 Status | 3D Fix, 2D Fix (Fix when the receiver doesn't say which) or Searching; satellites used and seen; position (in the **Settings > Location > Position format** you pick), altitude, speed, HDOP (accuracy: good, fair, poor) and the UTC time of the fix |
| 2 Sky | where each satellite is: the outer ring is the horizon, the middle ring 45 degrees up, north at the top. A filled dot is used in the fix. The colors and the legend show the system: GPS, GLONASS, Galileo, BeiDou, QZSS |
| 3 Signal | each satellite's signal strength as a bar; filled bars are used in the fix |
| 4 Grid | your Maidenhead grid locator (FN42li), and the position in degrees, minutes and seconds, then in decimal degrees (or degrees and decimal minutes when that is the format picked) |

"No GPS, or it is off" means the radio has no GPS or **Settings > Location > GPS** is off. A first fix outdoors takes
from a few seconds to a few minutes; indoors there may be none.

## With a computer (KISS and iGate)

Turn on **KISS on USB**, then run `tools/aprs_gate.py --port <radio port>`:

- `--kiss-tcp 8001`: APRS programs (APRSdroid, Xastir, YAAC) connect to TCP port 8001 and send through the radio. The
  radio sends only packets from your own callsign, at most one every 10 seconds after a burst of three.
  Only programs on the same computer can connect. To let a phone or another computer connect, add
  `--kiss-host 0.0.0.0`, or this computer's address on that network. There is no login, so anyone who can reach the
  port can transmit through the radio. Use this option only on a network you trust.
- `--call <your call>`: connects to APRS-IS. A radio that can receive APRS is then an iGate. It passes what it hears
  to APRS-IS. If you allow it, it also passes messages from APRS-IS to local stations back on the air.
- In USB network mode use `--port udp:<radio address>`.

The radio can't be in hotspot mode at the same time.

In USB network mode the radio does both without the helper. APRS programs connect to the radio's address on TCP
port 8001 directly ([Services on the radio](15-usb-network.md#services-on-the-radio)). The radio logs in to an
APRS-IS server itself ([APRS-IS from the radio](15-usb-network.md#aprs-is-from-the-radio)). KISS on USB must be on
for both.

### Packet radio with a computer

A build with the packet TNC can also carry packet radio connections (1200 baud) for a program with its own AX.25, such as
a mailbox or a terminal. In Tools > APRS:

1. Select a 25 kHz FM channel on the packet frequency, or set it in the VFO. The radio sends and receives packets there.
   **Frequency** on this page is only for APRS.
2. Turn on **Packet TNC**. KISS on USB goes on with it.
3. Connect the program to the radio's serial port as a KISS TNC (115200 baud).

The APRS page shows the packet frequency below the APRS one. On a channel that can't send packets (DMR, receive only,
outside the amateur bands) it says so, and the radio refuses the program's packets. On a repeater channel it sends on the
repeater's input, as PTT does. Packets still waiting when you change the channel are dropped.

While the program's packets go out, the status shows **AX25 PR TX**. Your own position from **Send position now** still
goes out on the APRS frequency and shows **TX APRS**. Stations heard lists packet radio stations too, with **PR** after
the callsign.

The radio then sends whatever the program sends, under any callsign, so you are responsible for what goes on the air. Your
own callsign must still be set in the radio, and it transmits only in amateur bands. PTT goes first. Automatic beacons,
the digipeater, the iGate and message acknowledgments rest until you turn Packet TNC off.

### Mail and chat on a TinyBox mailbox

With a TinyBox mailbox the **packet** build shows your mail, the bulletins and the chat as pages, and you need no mailbox
commands. **Packet radio** in the main menu, or **#** on the home screen, opens the start page. Each tile has a digit.

1. Press **9** (Connect) and pick the mailbox. The page shows each step: connected, key accepted, mail fetched.
2. The first time, the page shows a number such as `1AC2-F192-7028`. It belongs to the key the radio made for itself.
   Tell the mailbox's operator this number and your callsign. After they release the key, press **OK**. From then on the
   radio logs in by itself, and nobody else can write in your name.
3. The page says how much unread mail there is. Press **OK** to open it.

| Tile | What it does |
|---|---|
| 1 Mail | Inbox, sent mail and outbox; **#** changes between them. **OK** opens a mail, **\*** shows what else you can do with it |
| 2 Chat | The mailbox's chat boards. Pick one to enter it |
| 3 Bulletins | The rubrics and their bulletins |
| 4 Stations | Who is in your chat board, and the stations the radio heard. Pick one to write to it |
| 5 Write | A new mail |
| 6 Sync | Sends the outbox and fetches what is new |
| 7 Monitor, 8 Terminal | As below. While you are logged in, the terminal takes the mailbox's commands |
| 9 Connect, Disconn | Starts or ends the connection |

**Writing without much typing.** Pick a phrase with its digit. In a phrase with a time or a frequency, press Left or Right to
change it. **#** switches the phrases between English and German. The next page shows the whole mail: **1** sends it, **2**
adds another phrase, **3** lets you type a line. On the typing page, Up and Down pick a frequent word and OK takes it over.
The umlauts are on the keys of their letters.

You can write without a connection. The mail waits in the outbox and goes out the next time you connect.

**In the chat**, press **OK** to type a line. The digits work at once: 1 sends 73, 2 TNX, 3 a smile, 4 offers the phrases.
**\*** shows the rest, such as an answer or a reaction to a certain line. A line that mentions your callsign is highlighted.

Good to know:

- Mail and the outbox stay in the radio until you switch it off. The mailbox keeps your mail, so connect again to get it
  back, but send what is in the outbox first.
- Long texts are fetched when you open them, because each one takes time at 1200 baud.
- The key is part of the codeplug. Don't give a backup of your codeplug to others.
- Mail and chat can be read by everybody on the channel. The key only proves that they come from you.

### Packet radio without a computer

The **packet** build of the firmware also has a terminal: the radio itself connects to a mailbox, a node or another station.
It works in the VFO only: type the packet frequency on the home screen, and set FM and 25 kHz in the quick settings
(**\***) if they aren't yet. Its main menu has Packet radio, APRS, Tools and Settings. Set your callsign first.

1. Press OK and open **Packet radio**, or press **#** on the home screen. If the TinyBox tiles appear, press **0**.
2. Press **2** (Connect to...) and pick a station: those you used last, those heard, or **Type a callsign**. For a
   digipeater, type it after the callsign with a space between.
3. The terminal shows what the station sends. Up and Down scroll. Lists and help texts that are too wide for the display
   are drawn together: each entry starts at the left edge, and its further rows are moved in.
4. Press **\*** for the commands: list your mail, read a message, write one, disconnect and so on. Each has a digit, which
   also works without opening the list. **Read number** offers the messages of the last list.
5. Press **OK** to type a line of your own.

To write mail, choose **Write mail to...** and type the callsign. The mailbox asks for a subject: press OK and type it, then
the text line by line, then choose **End the mail**.

While a connection is up, the home screen shows it below the frequency: **Connected:**, the callsign and how long.

**When a station calls you.** Other stations can also connect to the radio, under your callsign with its SSID. You hear the
message tone, and the home screen shows the callsign and the last line the station sent. On another page the status line
shows both. The radio takes one connection at a time. It must be on the packet channel, but no page has to be open.

Press **#** on the home screen. The tiles are now **1** Monitor, **2** Terminal and **3** Disconn. In the terminal, press
**OK** to write a line, or **\*** for ten short texts such as "One moment, please." The digits 1 to 9 and 0 send them, from
the list or directly. In the list, **#** switches between English and German.

**Your own short texts** go into the radio from a computer, with `packet_texts.py` from the `tools` folder (it needs Python
and pyserial). Write a text file, for example `texts.txt`:

```
1 = Hello from Vienna!
2 = One moment, please.
0 = 73 and goodbye!
```

Connect the programming cable, close other programs that use the port, and run (with your port in place of COM10):

```
py tools\packet_texts.py write texts.txt --port COM10
```

A text has at most 80 characters. A digit you leave out keeps the radio's built-in text. The rest of the codeplug isn't
changed and the radio doesn't restart. `read` instead of `write` saves the radio's texts to a new file.

The commands are those of common mailboxes such as TinyBox, FBB or JNOS. Not every station knows all of them.

The packet TNC is always on in this build. You can talk on the channel as usual: packets wait while you hold PTT or someone is
talking, and PTT stops a packet being sent, which goes out again later. During a long conversation a connection can end.
Automatic APRS beacons rest during a connection and for 10 minutes after a program on the computer last sent something.
The radio doesn't sleep between packets, so the battery drains faster.

**Monitor** lists the last frames on the channel, with who sent them to whom. Those sent by the radio have an arrow. OK shows
one in full.

The radio uses your callsign with the SSID from the APRS page. If a program on the computer makes connections through the
radio as well, give it another SSID.
