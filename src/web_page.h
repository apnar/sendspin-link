// sendspin-link: the settings page (web_ui.h serves it at /).  One file, no external resources: the Link may
// have no route to the internet, and nothing should load from elsewhere.
#pragma once

inline constexpr const char WEB_PAGE[] = R"HTML(<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>sendspin-link</title>
<style>
:root { --bg:#f4f4f2; --card:#fff; --fg:#1d1d1b; --mute:#6b6b66; --line:#deded9; --accent:#0f766e; --warn:#b45309; --bad:#b91c1c; --ok:#15803d; }
@media (prefers-color-scheme: dark) {
  :root { --bg:#151514; --card:#1f1f1d; --fg:#ececea; --mute:#9a9a94; --line:#33332f; --accent:#2dd4bf; --warn:#f59e0b; --bad:#f87171; --ok:#4ade80; }
}
* { box-sizing: border-box; }
body { margin:0; background:var(--bg); color:var(--fg); font:15px/1.45 system-ui, -apple-system, "Segoe UI", sans-serif; }
header { padding:20px 20px 4px; max-width:860px; margin:auto; display:flex; align-items:baseline; gap:12px; flex-wrap:wrap; }
header h1 { font-size:22px; margin:0; }
header .sub { color:var(--mute); }
main { max-width:860px; margin:auto; padding:8px 20px 40px; }
section { background:var(--card); border:1px solid var(--line); border-radius:10px; padding:16px 18px; margin:14px 0; }
section h2 { font-size:16px; margin:0 0 4px; }
section > p.note { color:var(--mute); margin:0 0 12px; font-size:13.5px; }
.grid { display:grid; grid-template-columns:repeat(auto-fill, minmax(190px, 1fr)); gap:10px 18px; }
.stat .k { color:var(--mute); font-size:12.5px; text-transform:uppercase; letter-spacing:.04em; }
.stat .v { font-size:16px; font-variant-numeric:tabular-nums; }
.row { display:grid; grid-template-columns:220px 1fr; gap:6px 16px; align-items:start; padding:8px 0; border-top:1px solid var(--line); }
.row:first-of-type { border-top:0; }
.row label { font-weight:500; padding-top:6px; }
.row .help { color:var(--mute); font-size:13px; margin-top:3px; }
input[type=text], input[type=number], input[type=password], select { font:inherit; color:inherit; background:var(--bg); border:1px solid var(--line); border-radius:6px; padding:6px 8px; width:100%; max-width:320px; }
input[type=range] { width:100%; max-width:320px; accent-color:var(--accent); }
.actions { display:flex; gap:10px; align-items:center; margin-top:12px; flex-wrap:wrap; }
button { font:inherit; border:1px solid var(--accent); background:var(--accent); color:#fff; border-radius:6px; padding:7px 14px; cursor:pointer; }
@media (prefers-color-scheme: dark) { button { color:#0b2522; } }
button.plain { background:transparent; color:var(--accent); }
button:disabled { opacity:.4; cursor:not-allowed; }
button.danger { border-color:var(--bad); background:transparent; color:var(--bad); }
.msg { font-size:13.5px; }
.msg.ok { color:var(--ok); } .msg.err { color:var(--bad); white-space:pre-line; } .msg.warn { color:var(--warn); }
.dot { display:inline-block; width:9px; height:9px; border-radius:50%; background:var(--mute); margin-right:6px; vertical-align:1px; }
.dot.on { background:var(--ok); } .dot.off { background:var(--bad); }
.banner { border:1px solid var(--warn); color:var(--warn); background:transparent; border-radius:10px; padding:12px 16px; margin:14px 0; display:none; }
.banner b { color:var(--fg); }
pre { background:var(--bg); border:1px solid var(--line); border-radius:6px; padding:10px; max-height:420px; overflow:auto; font-size:12px; white-space:pre-wrap; word-break:break-all; }
a { color:var(--accent); }
.hidden { display:none !important; }
@media (max-width:600px) { .row { grid-template-columns:1fr; } .row label { padding-top:0; } }
</style>
</head>
<body>
<header><h1 id="title">Echo Link</h1><span class="sub" id="subtitle">sendspin-link</span></header>
<main>

<div class="banner" id="nopw-banner">
  <b>This page has no password.</b> Anyone on your network can change the Link's settings, its network and its
  updates. Set one under <a href="#web_password">Password</a>.
  <div class="actions"><button class="plain" id="nopw-hide">Hide this in this browser</button></div>
</div>

<div class="banner" id="confirm-banner">
  <b>New network settings are on trial.</b> They go back to the previous ones in <span id="confirm-left">?</span> s
  unless you confirm them from here.
  <div class="actions"><button id="confirm-btn">Keep these settings</button></div>
</div>

<section id="ap-sec" class="hidden">
  <h2>Set up Wi-Fi</h2>
  <p class="note">The Link has no network and offers this page on its own Wi-Fi network. Pick your Wi-Fi and give its
  password: the Link joins it, and this network goes away a minute later. Then put your phone back on your Wi-Fi and
  open the address shown below.</p>
  <form id="ap-form">
    <div class="row"><label for="ap_ssid">Wi-Fi network</label>
      <div><input type="text" id="ap_ssid" maxlength="32" autocomplete="off">
        <button type="button" class="plain" id="ap-scan" style="margin-left:6px">Scan</button>
        <div id="ap-list" class="hidden"></div></div></div>
    <div class="row"><label for="ap_password">Password</label>
      <div><input type="password" id="ap_password" maxlength="63" autocomplete="off">
      <div class="help">Empty for an open network.</div></div></div>
    <div class="actions"><button>Join</button><span class="msg" id="ap-msg"></span></div>
  </form>
</section>

<section>
  <h2>Status</h2>
  <div class="grid" id="status"></div>
</section>

<section>
  <h2>Control</h2>
  <div class="row"><label for="ctl-vol">Volume</label>
    <div><input type="range" id="ctl-vol" min="0" max="100" step="1"> <span id="ctl-vol-n">?</span>%
    <button type="button" class="plain" id="ctl-mute" style="margin-left:6px">Mute</button></div></div>
  <div class="row"><label>Playback</label>
    <div><button type="button" class="plain" id="ctl-prev">&#9198; Previous</button>
    <button type="button" class="plain" id="ctl-play">&#9199; Play / pause</button>
    <button type="button" class="plain" id="ctl-next">Next &#9197;</button> <span class="msg" id="ctl-msg"></span></div></div>
</section>

<section id="system-sec" class="hidden">
  <h2>System</h2>
  <p class="note">Read-only. The CPU speed and its supply voltage follow the load; the CPUs slow down by themselves
  when the chip gets hot, and the kernel switches the Link off before it could be damaged.</p>
  <div class="grid" id="system"></div>
</section>

<section>
  <h2>Player</h2>
  <p class="note">Where the line-in plays when its signal appears, and the sync delay, are set in Music Assistant
  (the player's settings: "Source autostart target" and the delay).</p>
  <form data-api="/api/settings">
    <div class="row"><label for="name">Name</label>
      <div><input type="text" id="name" name="name" maxlength="63">
      <div class="help">As Music Assistant shows it. Saving restarts the player.</div></div></div>
    <div class="row"><label for="startup_volume">Volume at start</label>
      <div><select id="startup_volume_mode"><option value="last">The last volume</option><option value="fixed">A fixed volume</option></select>
      <input type="number" id="startup_volume_n" min="0" max="100" style="max-width:90px" class="hidden"> <span id="startup_volume_pct" class="hidden">%</span>
      <input type="hidden" id="startup_volume" name="startup_volume"></div></div>
    <div class="row"><label for="max_volume">Maximum volume</label>
      <div><input type="range" id="max_volume" name="max_volume" min="10" max="100" step="1"> <span data-show="max_volume"></span>%
      <div class="help">The player's 100 % plays at this level. Protects speakers and ears on the variable outputs.</div></div></div>
    <div class="actions"><button>Save</button><span class="msg"></span></div>
  </form>
</section>

<section class="hw">
  <h2>Inputs</h2>
  <p class="note">The selected input is what the Link streams to Music Assistant as a Live Input.</p>
  <form data-api="/api/settings">
    <div class="row"><label for="line_in">Line-in streaming</label>
      <div><select id="line_in" name="line_in"><option value="on">On</option><option value="off">Off</option></select>
      <div class="help">Off: the Link is only a player, and Music Assistant sees no input. Saving restarts the player.</div></div></div>
    <div class="row"><label for="input">Input</label>
      <div><select id="input" name="input">
        <option value="auto">Automatic</option><option value="rca">RCA (analog)</option>
        <option value="optical">Optical</option><option value="coax">Coaxial</option></select>
      <div class="help">Automatic uses a digital input as soon as its cable is plugged in, otherwise the RCA jacks (they
      have no plug detection).</div></div></div>
    <div class="row" id="prio-row"><label for="auto_priority">With both digital inputs plugged</label>
      <div><select id="auto_priority" name="auto_priority"><option value="optical">Optical first</option><option value="coax">Coaxial first</option></select></div></div>
    <div class="row"><label for="line_in_gain">RCA input gain</label>
      <div><input type="range" id="line_in_gain" name="line_in_gain" min="-15" max="15" step="1"> <span data-show="line_in_gain"></span> dB
      <div class="help">The ADC's gain on the RCA jacks (+8 dB is Amazon's). Lower it when the status shows the line-in
      clipping; raise it for a quiet source. The digital inputs are as they arrive. The RCA input is line level: a
      turntable needs a phono preamp.</div></div></div>
    <div class="row"><label for="monitor">Play the input here</label>
      <div><select id="monitor" name="monitor"><option value="off">Off</option><option value="no_server">While Music Assistant is away</option><option value="idle">Whenever nothing else plays</option></select>
      <div class="help">The Link plays its own input on its outputs directly, with little delay (a preamp), while the
      input has signal: only while no Music Assistant is connected, or whenever nothing else plays here (after 5 s, so
      Music Assistant's own start of the input comes first). A stream from Music Assistant takes over at once.</div></div></div>
    <div class="row"><label for="line_in_bits">Samples to Music Assistant</label>
      <div><select id="line_in_bits" name="line_in_bits"><option value="24">24-bit</option><option value="16">16-bit</option></select>
      <div class="help">24-bit keeps the converter's full resolution (FLAC either way). Saving restarts the player.</div></div></div>
    <div class="row"><label for="signal_threshold">Signal threshold</label>
      <div><input type="range" id="signal_threshold" name="signal_threshold" min="-90" max="-10" step="1"> <span data-show="signal_threshold"></span> dBFS
      <div class="help">Louder than this counts as a signal. Current level: <span id="level-now">?</span> dBFS.</div></div></div>
    <div class="row"><label for="signal_hold">Silence before "stopped"</label>
      <div><input type="number" id="signal_hold" name="signal_hold" min="1" max="600" style="max-width:110px"> s
      <div class="help">How long the input must stay quiet before the signal counts as gone. Raise it for records, to
      cover the gap between tracks or turning the record over.</div></div></div>
    <div class="actions"><button>Save</button><span class="msg"></span></div>
  </form>
</section>

<section class="hw" id="bt-sec">
  <h2>Bluetooth audio</h2>
  <p class="note">A phone, tablet or computer can play to the Link over Bluetooth, as to a Bluetooth speaker. Pair it
  once: turn Bluetooth audio on, press <i>Pair a phone</i> (or the button in Home Assistant), then pick the Link in the
  phone's Bluetooth settings within 2 minutes; no code is asked for. After that the phone connects whenever you choose
  the Link. The newest wins: a phone that starts playing pauses Music Assistant here, and Music Assistant starting
  again pauses the phone. The phone's volume is the Link's, and the action button plays, pauses and skips on the phone
  while it is the phone's music that plays.</p>
  <div class="grid"><div class="stat"><div class="k">Now</div><div class="v" id="bt-now">?</div></div>
    <div class="stat"><div class="k">Stream</div><div class="v" id="bt-codec">none</div></div></div>
  <form data-api="/api/settings">
    <div class="row"><label for="bluetooth_audio">Bluetooth audio</label>
      <div><select id="bluetooth_audio" name="bluetooth_audio"><option value="off">Off</option><option value="on">On</option></select>
      <div class="help">On, the Link's Bluetooth radio stays on. It shares its antenna with Wi-Fi: on 2.4 GHz Wi-Fi
      the music may stutter (Ethernet or 5 GHz Wi-Fi is best). Only phones paired here can connect; pairing is open
      only for the 2 minutes after <i>Pair a phone</i>, and the first phone to pair closes it.</div></div></div>
    <div class="actions"><button>Save</button><span class="msg"></span></div>
  </form>
  <div class="actions"><button type="button" id="bt-pair">Pair a phone</button><span class="msg" id="bt-msg"></span></div>
  <div class="grid" id="bt-paired"></div>
</section>

<section class="hw">
  <h2>Outputs</h2>
  <p class="note">The headphone jack always follows the volume, and is silent while nothing is plugged into it. Muting
  the player silences every output, fixed ones too.</p>
  <form data-api="/api/settings">
    <div class="row"><label for="line_out">RCA outputs</label>
      <div><select id="line_out" name="line_out"><option value="variable">Volume-controlled</option><option value="fixed">Fixed line level</option></select>
      <div class="help">Fixed: for an amplifier or receiver that has its own volume control. Music Assistant's volume
      then only changes the headphones.</div></div></div>
    <div class="row" id="level-row"><label for="line_out_level">Fixed level</label>
      <div><input type="range" id="line_out_level" name="line_out_level" min="0" max="100" step="1"> <span data-show="line_out_level"></span>%
      <div class="help">100 % is the level Amazon's own software used (3 dB below the DAC's full scale).</div></div></div>
    <div class="row"><label for="hires">Highest rate</label>
      <div><select id="hires" name="hires"><option value="96">Up to 96 kHz (a hi-res track at its own rate)</option><option value="48">Up to 48 kHz</option></select>
      <div class="help">Up to 96 kHz, a 88.2 or 96 kHz track plays at its rate; 48 kHz: Music Assistant converts it to 48 kHz
      (for an optical or coax receiver that cannot take 96 kHz). Restarts the player.</div></div></div>
    <div class="row"><label for="digital_out">Optical/coax outputs</label>
      <div><select id="digital_out" name="digital_out"><option value="fixed">As the stream is</option><option value="variable">Volume-controlled</option></select>
      <div class="help">As the stream is: bit-exact, for a receiver or DAC with its own volume control. Volume-controlled:
      for powered speakers or a soundbar without one; the volume is applied to the samples (24-bit, dithered).</div></div></div>
    <div class="row"><label for="hp_mutes_rca">Headphones plugged in</label>
      <div><select id="hp_mutes_rca" name="hp_mutes_rca"><option value="off">The RCA outputs play on</option><option value="on">The RCA outputs and the sub go silent</option></select></div></div>
    <div class="row"><label for="sub_out">Sub out</label>
      <div><select id="sub_out" name="sub_out"><option value="lowpass">Low-pass (the Link's crossover)</option>
        <option value="full">Full range (the sub filters)</option><option value="off">Off</option></select>
      <div class="help">The SUB OUT jack: left and right mixed to mono. Its volume follows the RCA outputs.</div></div></div>
    <div class="row sub-row"><label for="sub_crossover">Crossover</label>
      <div><input type="range" id="sub_crossover" name="sub_crossover" min="40" max="200" step="5"> <span data-show="sub_crossover"></span> Hz
      <div class="help">4th-order Linkwitz-Riley. Below it goes to the sub; with the high-pass on, above it to the RCA
      outputs. 80 Hz suits most speakers; small speakers want a higher one.</div></div></div>
    <div class="row sub-row"><label for="sub_level">Sub level</label>
      <div><input type="range" id="sub_level" name="sub_level" min="-12" max="12" step="1"> <span data-show="sub_level"></span> dB
      <div class="help">Against the RCA outputs, set on the DAC. Near full volume a level above 0 dB is partly
      digital and loud bass can clip: prefer the sub's own gain.</div></div></div>
    <div class="row sub-row"><label for="sub_polarity">Sub polarity</label>
      <div><select id="sub_polarity" name="sub_polarity"><option value="normal">Normal</option><option value="inverted">Inverted</option></select>
      <div class="help">Try both from the listening spot: keep the one with more bass around the crossover.</div></div></div>
    <div class="row sub-row"><label for="sub_delay">Sub delay</label>
      <div><input type="range" id="sub_delay" name="sub_delay" min="0" max="10" step="1"> <span data-show="sub_delay"></span> ms
      <div class="help">Delays the sub alone, when it stands farther forward than the main speakers: about 1 ms for
      each 34 cm it is nearer to you than they are. With the polarity, tune it by ear at the crossover.</div></div></div>
    <div class="row sub-row"><label for="mains_highpass">RCA high-pass</label>
      <div><select id="mains_highpass" name="mains_highpass"><option value="off">Off (full range)</option><option value="on">On, at the crossover</option></select>
      <div class="help">Takes the deep bass off the RCA outputs, so small speakers play louder and cleaner. The
      headphones and the optical / coaxial outputs stay full range. Only while the sub out is on (with it off,
      nothing would play the bass).</div></div></div>
    <div class="actions"><button>Save</button><span class="msg"></span></div>
  </form>
  <h3 style="margin:14px 0 4px">Tone (RCA outputs)</h3>
  <form data-api="/api/settings">
    <div class="row"><label for="bass">Bass</label>
      <div><input type="range" id="bass" name="bass" min="-12" max="12" step="1"> <span data-show="bass"></span> dB</div></div>
    <div class="row"><label for="treble">Treble</label>
      <div><input type="range" id="treble" name="treble" min="-12" max="12" step="1"> <span data-show="treble"></span> dB
      <div class="help">Shelves at 100 Hz and 8 kHz. A boost lowers the whole RCA level by as much first, so a loud
      recording cannot clip: turn the volume up to make it up.</div></div></div>
    <div class="row"><label for="balance">Balance</label>
      <div><input type="range" id="balance" name="balance" min="-100" max="100" step="5"> <span data-show="balance"></span>
      <div class="help">-100: left only; 100: right only.</div></div></div>
    <div class="row"><label for="rca_mono">Mono</label>
      <div><select id="rca_mono" name="rca_mono"><option value="off">Stereo</option><option value="on">Mono (both outputs the same)</option></select>
      <div class="help">For one speaker, or speakers in different rooms. The headphones and the optical / coaxial
      outputs stay as the stream is.</div></div></div>
    <div class="actions"><button>Save</button><span class="msg"></span></div>
  </form>
  <div class="actions"><button type="button" class="plain" id="tone-btn">Play a test tone</button>
    <span class="msg" id="tone-msg"></span></div>
  <p class="note">While nothing plays: 1.5 s on the left, 1.5 s on the right, then 2 s of a 50 Hz tone the sub should
  play, at the player's volume.</p>
</section>

<section class="hw">
  <h2>Knob, button and lights</h2>
  <form data-api="/api/settings">
    <div class="row"><label for="knob_step">Knob sensitivity</label>
      <div><input type="range" id="knob_step" name="knob_step" min="1" max="10" step="1"> <span data-show="knob_step"></span>
      <div class="help">Volume points per step of the knob.</div></div></div>
    <div class="row"><label for="knob_target">Knob sets</label>
      <div><select id="knob_target" name="knob_target"><option value="player">This player's volume</option><option value="group">The whole group's volume</option></select></div></div>
    <div class="row"><label for="button">Action button</label>
      <div><select id="button" name="button"><option value="play_pause">Play / pause</option><option value="mute">Mute / unmute</option><option value="none">Nothing</option></select></div></div>
    <p class="note">Two presses in a row skip to the next track, three go back. A live input (the line-in) cannot be paused: the button mutes it instead.</p>
    <div class="row"><label for="visualizer">Ring visualizer</label>
      <div><select id="visualizer" name="visualizer"><option value="off">Off</option><option value="level">The level (a bar)</option><option value="beat">The beat (a pulse)</option></select>
      <div class="help">The music on the ring while the Link plays, in time with it (Music Assistant works it out).
      Muting, no network and the button's wait still show over it. Saving restarts the player.</div></div></div>
    <div class="row"><label for="led_brightness">Light brightness</label>
      <div><input type="range" id="led_brightness" name="led_brightness" min="0" max="100" step="1"> <span data-show="led_brightness"></span>%</div></div>
    <div class="row"><label for="led_volume">Show the volume</label>
      <div><select id="led_volume" name="led_volume"><option value="on">On the ring, for 2 s after a change</option><option value="off">Never (keep the ring dark)</option></select></div></div>
    <div class="row"><label for="status_light">Status light</label>
      <div><select id="status_light" name="status_light"><option value="off">Off (the button dark when idle)</option><option value="on">On: the button dim green while all is well</option></select>
      <div class="help">All is well: Music Assistant connected and its clock synced. The other lights still show over it.</div></div></div>
    <div class="row"><label for="button_color">Button colour</label>
      <div><select id="button_color" name="button_color"><option value="off">Off</option><option value="on">The music's colour while it plays</option></select>
      <div class="help">The dominant colour of what plays, from its cover art (Music Assistant's colour role), as dim as
      the status light; when nothing plays, the status light (or dark) again.</div></div></div>
    <div class="actions"><button>Save</button><span class="msg"></span></div>
  </form>
</section>

<section class="net">
  <h2>Network</h2>
  <p class="note">Changes are tried first: they go back to the previous settings after 90 seconds unless you open the
  page at the new address and keep them.</p>
  <form data-api="/api/network" id="net-form">
    <div class="row"><label for="hostname">Host name</label>
      <div><input type="text" id="hostname" name="hostname" maxlength="63">
      <div class="help">Also its mDNS name: <span id="mdns-name"></span></div></div></div>
    <div class="row"><label for="connection">Connection</label>
      <div><select id="connection" name="connection">
        <option value="auto">Automatic</option>
        <option value="ethernet">Ethernet only</option><option value="wifi">Wi-Fi only</option></select>
      <div class="help">Automatic uses Ethernet while its cable is plugged in and Wi-Fi otherwise, switching within
      seconds. The address settings below are the connection's in use.</div></div></div>
    <div class="row"><label for="wifi_ssid">Wi-Fi network</label>
      <div><input type="text" id="wifi_ssid" name="wifi_ssid" maxlength="32" autocomplete="off">
        <button type="button" class="plain" id="wifi-scan" style="margin-left:6px">Scan</button>
        <div id="wifi-list" class="hidden" style="margin-top:6px"></div>
        <div class="help">WPA2, WPA3 or open. Leave it empty for no Wi-Fi.</div></div></div>
    <div class="row"><label for="wifi_open">Security</label>
      <div><select id="wifi_open" name="wifi_open"><option value="off">Password (WPA2 / WPA3)</option><option value="on">Open network</option></select></div></div>
    <div class="row" id="wifi-pw-row"><label for="wifi_password">Wi-Fi password</label>
      <div><input type="password" id="wifi_password" name="wifi_password" maxlength="64" autocomplete="new-password">
        <div class="help">Kept on the Link only (WPA3 needs the password itself; WPA2 a key derived from it).</div></div></div>
    <div class="row"><label for="wifi_country">Wi-Fi country</label>
      <div><input type="text" id="wifi_country" name="wifi_country" maxlength="2" style="max-width:70px;text-transform:uppercase" autocomplete="off">
      <div class="help">Two letters (ISO 3166, such as US or DE): which channels and transmit power the Wi-Fi may use.</div></div></div>
    <div class="row"><label>Check</label>
      <div><button type="button" class="plain" id="wifi-test">Test Wi-Fi</button> <span class="msg" id="wifi-test-msg"></span>
        <div class="help">Joins the network beside the connection in use and asks for an address, without switching over.</div></div></div>
    <div class="row"><label for="mode">Address</label>
      <div><select id="mode" name="mode"><option value="dhcp">Automatic (DHCP)</option><option value="static">Static</option></select></div></div>
    <div class="static-only">
      <div class="row"><label for="address">Address / prefix</label>
        <div><input type="text" id="address" name="address" placeholder="192.0.2.50/24"></div></div>
      <div class="row"><label for="gateway">Gateway</label>
        <div><input type="text" id="gateway" name="gateway" placeholder="192.0.2.1"></div></div>
      <div class="row"><label for="dns">DNS server</label>
        <div><input type="text" id="dns" name="dns" placeholder="the gateway"></div></div>
    </div>
    <div class="row"><label for="ipv6">IPv6</label>
      <div><select id="ipv6" name="ipv6"><option value="on">On</option><option value="off">Off (IPv4 only)</option></select>
      <div class="help">On: addresses from the router's IPv6 prefixes beside IPv4, announced over mDNS; the page,
      Home Assistant's API and the player answer on both.</div></div></div>
    <div class="row"><label for="ntp">Time servers</label>
      <div><input type="text" id="ntp" name="ntp">
      <div class="help">Separated by spaces. Used while Home Assistant does not keep the clock (see Time).</div></div></div>
    <div class="actions"><button>Apply</button><span class="msg"></span></div>
  </form>
</section>

<section class="net">
  <h2>Time</h2>
  <p class="note">The Link's clock is for its logs and the time of day; playback keeps its own clock with Music
  Assistant either way.</p>
  <div class="grid"><div class="stat"><div class="k">Now on the Link</div><div class="v" id="clock-now">?</div></div>
    <div class="stat"><div class="k">Set by</div><div class="v" id="clock-src">?</div></div></div>
  <form data-api="/api/settings">
    <div class="row"><label for="time_source">Time source</label>
      <div><select id="time_source" name="time_source">
        <option value="auto">Automatic</option>
        <option value="ntp">Time servers (NTP) only</option><option value="ha">Home Assistant only</option></select>
      <div class="help">Automatic takes the time and timezone from Home Assistant once it has adopted the Link, and
      uses the time servers in the network settings when Home Assistant has been away for 10 minutes. Home
      Assistant gives whole seconds; time servers are more precise.</div></div></div>
    <div class="actions"><button>Save</button><span class="msg"></span></div>
  </form>
</section>

<section class="net">
  <h2>Setup from a phone</h2>
  <p class="note">A Link without a network offers its setup over Bluetooth (Improv Wi-Fi): in the Home Assistant app,
  Settings, Devices &amp; services, Add device, pick the Link, then your Wi-Fi and its password. A Link that Home
  Assistant has adopted, that has a password here, or that has been on a network before, waits 10 minutes without a network first, and then takes a
  new network only after a press of its action button, made while the app asks for it. The setup is not
  offered at other times (and Bluetooth is off, unless <i>Bluetooth audio</i> is on).</p>
  <div class="grid"><div class="stat"><div class="k">Now</div><div class="v" id="improv-now">?</div></div></div>
  <form data-api="/api/settings">
    <div class="row"><label for="setup_ap">Setup Wi-Fi network</label>
      <div><select id="setup_ap" name="setup_ap"><option value="on">When there is no network</option>
        <option value="off">Never</option></select>
      <div class="help">Without a network (20 s for a new Link, 10 minutes for one that was set up) the Link also
      offers an open Wi-Fi network, "&lt;its name&gt; Setup &lt;id&gt;", whose page (http://10.94.173.1/, which a phone
      opens by itself) joins your Wi-Fi. A Link that was set up takes it only with a press of its action button.
      Only the setup is served there, and nothing asks for this page's password.</div></div></div>
    <div class="row"><label for="improv">Offer the setup</label>
      <div><select id="improv" name="improv"><option value="on">When there is no network</option>
        <option value="off">Never (Bluetooth stays off)</option></select>
      <div class="help">Off, a Link that loses its network can only be reached again with an Ethernet cable (the
      action button held 10 s resets the network to automatic).</div></div></div>
    <div class="actions"><button>Save</button><span class="msg"></span></div>
  </form>
</section>

<section>
  <h2>Pairing with Music Assistant</h2>
  <p class="note">With Home Assistant, Music Assistant pairs by itself (below). Without it, add the player in Music
  Assistant (its Sendspin player settings) and choose pairing by code: the code shows here, and a press of the
  Link's action button (the ring and the button blink) allows it. With a page password, the pairing token below works
  too.</p>
  <div class="banner" id="pair-banner" style="display:none"></div>
  <div class="grid"><div class="stat"><div class="k">Paired session</div><div class="v" id="pair-state">?</div></div>
    <div class="stat"><div class="k">Last attempt</div><div class="v" id="pair-last">none</div></div></div>
  <div class="row hidden" id="pair-token-row"><label for="pair-token">Pairing token</label>
    <div><input type="text" id="pair-token" readonly>
    <div class="help">A secret: whoever has it can pair a server with this Link. Shown only while the page has a password.</div></div></div>
</section>

<section id="ha-card" class="hidden">
  <h2>Home Assistant</h2>
  <p class="note">The Link appears in Home Assistant as an ESPHome device (<span id="ha-node"></span>): open Settings,
  Devices &amp; services, and add it where Home Assistant offers it. Home Assistant then sets its own encryption key,
  and Music Assistant pairs with the player by itself.</p>
  <div class="grid"><div class="stat"><div class="k">Adopted</div><div class="v" id="ha-key">?</div></div>
    <div class="stat"><div class="k">Connections</div><div class="v" id="ha-clients">?</div></div></div>
  <div class="actions"><button class="plain" id="ha-forget">Forget Home Assistant's key</button><span class="msg" id="ha-msg"></span></div>
  <p class="note" style="margin-top:8px">Forgetting the key lets a Home Assistant adopt the Link again, for example
  after the device was removed there while the Link was off.</p>
</section>

<section>
  <h2>Password</h2>
  <p class="note" id="pw-state">This page has no password.</p>
  <form data-api="/api/settings" id="pw-form">
    <div class="row"><label for="web_password">New password</label>
      <div><input type="password" id="web_password" name="web_password" maxlength="64" autocomplete="new-password">
      <div class="help">Leave it empty and save to remove the password. Your browser asks for it next time (any user
      name). It protects the page from casual use on the LAN; the connection itself is not encrypted.</div></div></div>
    <div class="actions"><button>Save</button><span class="msg"></span></div>
  </form>
</section>

<section id="update-sec" class="hidden">
  <h2>Updates</h2>
  <p class="note">Updates of the player itself (the kernel and the Linux root are updated by hand). A new version runs
  on trial: if it stops three times within its first minute, or its parts (this page, Home Assistant's connection, the
  sound card) are not up after 5 minutes, the previous one comes back by itself. A version that needs a newer Linux
  root than this Link's is refused.</p>
  <div class="grid">
    <div class="stat"><div class="k">This version</div><div class="v" id="upd-version">?</div></div>
    <div class="stat"><div class="k">Last change</div><div class="v" id="upd-last">-</div></div>
    <div class="stat"><div class="k">Linux root</div><div class="v" id="upd-root">-</div></div>
  </div>
  <div class="actions">
    <button class="plain" id="upd-check">Check for an update</button>
    <button class="hidden" id="upd-install">Install</button>
    <button class="plain hidden" id="upd-back">Go back</button>
    <span class="msg" id="upd-msg"></span>
  </div>
  <div class="actions">
    <input type="file" id="upd-file">
    <button class="plain" id="upd-upload">Install this file</button>
  </div>
  <p class="note" style="margin-top:8px">Checking asks GitHub (only when you press the button) for the project's latest
  release. A file: the <code>sendspin-link-armv7</code> binary of a release, or one you built.</p>
</section>

<section>
  <h2>Backup</h2>
  <p class="note">The settings as a file, to keep or to set up another Link the same way. The device's identity (its
  pairing with Music Assistant, Home Assistant's key) is not in it, and restored onto another Link the player name,
  host name and address stay that Link's own.</p>
  <div class="actions">
    <button class="plain" id="backup-btn">Download a backup</button>
    <label id="backup-secrets-l" class="hidden"><input type="checkbox" id="backup-secrets"> with the passwords</label>
  </div>
  <div class="actions">
    <input type="file" id="restore-file" accept=".txt,text/plain">
    <label class="net"><input type="checkbox" id="restore-net"> also the network settings (on trial)</label>
    <button class="plain" id="restore-btn">Restore</button>
    <span class="msg" id="restore-msg"></span>
  </div>
  <p class="note" style="margin-top:8px">The passwords (this page's, the Wi-Fi's) can go in only while this page has a
  password itself. Restored without them, Wi-Fi keeps the key the Link has for the same network.</p>
</section>

<section>
  <h2>Maintenance</h2>
  <form data-api="/api/settings">
    <div class="row"><label for="syslog">Syslog server</label>
      <div><input type="text" id="syslog" name="syslog" maxlength="100" placeholder="none">
      <div class="help">A host name or address (:port, 514 by default): the player's log also goes there over UDP.
      Empty: off.</div></div></div>
    <div class="actions"><button>Save</button><span class="msg"></span></div>
  </form>
  <div class="actions" style="margin-top:0">
    <button class="plain" id="log-btn">Show the log</button>
    <button class="plain" id="diag-btn">Download diagnostics</button>
    <button class="plain" id="restart-btn">Restart the player</button>
    <button class="danger hw-linux" id="reboot-btn">Reboot the Link</button>
    <button class="danger hidden" id="factory-btn">Factory reset</button>
    <span class="msg" id="maint-msg"></span>
  </div>
  <pre id="log" class="hidden"></pre>
</section>

</main>
<script>
"use strict";
const $ = (s, r = document) => r.querySelector(s);
const $$ = (s, r = document) => [...r.querySelectorAll(s)];
let caps = {}, confirmTimer = null;

async function post(url, data) {
  const r = await fetch(url, { method: "POST", headers: { "X-Sendspin-Link": "1",
    "Content-Type": "application/x-www-form-urlencoded" }, body: new URLSearchParams(data) });
  if (!r.ok) throw new Error(r.status + " " + (await r.text()));
  return r.json();
}
function msg(el, text, kind) { el.textContent = text; el.className = "msg " + (kind || ""); }
// Without a page password the Link asks for a press of its action button before it hands itself over (an update, a
// factory reset, forgetting Home Assistant's key): wait for it, then the action's own answer.  r: the first answer
const sleep = ms => new Promise(res => setTimeout(res, ms));
async function viaButton(r, m) {
  if (r.job && !r.press) {   // (with a password: running already, its answer comes in the status)
    msg(m, "Working\u2026", "warn");
    const end = Date.now() + 240000;
    let lost = 0;
    while (Date.now() < end) {
      await sleep(700);
      let d;
      try { d = await (await fetch("/api/status")).json(); lost = 0; }
      catch (e) { if (++lost > 2) return { ok: true, restarting: true }; continue; }   // (restarting into it)
      if (d.press_done && d.press_done.id === r.job) return d.press_done.result;
    }
    return { ok: false, errors: "No answer in time: reload the page." };
  }
  if (!r.press) return r;
  msg(m, `This page has no password: press the Link's action button (it blinks purple) within ${r.within} s to ${r.what}.`, "warn");
  const end = Date.now() + (r.within + 5) * 1000;
  let pressed = false, lost = 0;
  for (;;) {
    await sleep(700);
    let d;
    try { d = await (await fetch("/api/status")).json(); lost = 0; }
    catch (e) { if (pressed && ++lost > 2) return { ok: true, restarting: true }; continue; }   // (restarting into it)
    if (d.press_done && d.press_done.id === r.id) return d.press_done.result;
    if (d.press_busy === r.id) { if (!pressed) msg(m, "Pressed; working\u2026", "warn"); pressed = true; continue; }
    if (d.press && d.press.id === r.id) { if (Date.now() < end) continue; }
    return { ok: false, errors: "The button was not pressed in time (or another request came in): nothing was done." };
  }
}
function esc(s) { return String(s).replace(/[&<>"]/g, c => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;" })[c]); }

function syncShown() {
  $$("[data-show]").forEach(s => { const i = $("#" + s.dataset.show); if (i) s.textContent = i.value; });
  $("#level-row").classList.toggle("hidden", $("#line_out").value !== "fixed");
  $$(".sub-row").forEach(r => r.classList.toggle("hidden", $("#sub_out").value === "off"));
  $("#prio-row").classList.toggle("hidden", $("#input").value !== "auto");
  $$(".static-only").forEach(e => e.classList.toggle("hidden", $("#mode").value !== "static"));
  $("#wifi-pw-row").classList.toggle("hidden", $("#wifi_open").value === "on");
  const fixed = $("#startup_volume_mode").value === "fixed";
  $("#startup_volume_n").classList.toggle("hidden", !fixed);
  $("#startup_volume_pct").classList.toggle("hidden", !fixed);
  $("#startup_volume").value = fixed ? ($("#startup_volume_n").value || "30") : "last";
  $("#mdns-name").textContent = ($("#hostname").value || "?") + ".local";
}

async function loadSettings() {
  const d = await (await fetch("/api/settings")).json();
  caps = d.caps;
  $$(".hw").forEach(e => e.classList.toggle("hidden", !caps.hw));
  $$(".net").forEach(e => e.classList.toggle("hidden", !caps.network));
  $$(".hw-linux").forEach(e => e.classList.toggle("hidden", !caps.network));
  for (const [k, v] of Object.entries(d.settings)) { const el = $("#" + k); if (el && el.name) el.value = v; }
  const sv = d.settings.startup_volume;
  $("#startup_volume_mode").value = sv === "last" ? "last" : "fixed";
  if (sv !== "last") $("#startup_volume_n").value = sv;
  $("#web_password").value = "";
  $("#pw-state").textContent = d.settings.password_set ? "This page is protected by a password." : "This page has no password.";
  $("#backup-secrets-l").classList.toggle("hidden", !d.settings.password_set);
  $("#nopw-banner").style.display = d.settings.password_set || localStorage.getItem("nopw-hidden") ? "none" : "block";
  $("#update-sec").classList.toggle("hidden", !caps.update);
  $("#factory-btn").classList.toggle("hidden", !caps.factory_reset);
  $("#pair-token-row").classList.toggle("hidden", !d.pairing_token);
  $("#pair-token").value = d.pairing_token || "";
  if (caps.update && d.update) {
    $("#upd-version").textContent = caps.version;
    $("#upd-last").textContent = d.update.last || "-";
    $("#upd-root").textContent = "level " + d.update.root + (d.update.root < d.update.root_needed ?
      " (this player needs " + d.update.root_needed + ": update the root)" : "");
    const back = $("#upd-back");
    back.classList.toggle("hidden", !d.update.prev);
    back.textContent = "Go back to " + (d.update.prev_version || "the previous version");
  }
  if (d.network) {
    for (const [k, v] of Object.entries(d.network)) { const el = $("#" + k); if (el && typeof v === "string") el.value = v; }
    $("#wifi_open").value = d.network.wifi_open ? "on" : "off";
    $("#wifi_password").value = "";
    $("#wifi_password").placeholder = !d.network.wifi_saved || d.network.wifi_open ? "" :
      d.network.wifi_wpa3 ? "saved: leave empty to keep it" : "saved for WPA2 only: enter it again for WPA3";
  }
  syncShown();
}

let btState = {};
function renderBt(b) {
  $("#bt-sec").classList.toggle("hidden", !b);
  if (!b) return;
  btState = b;
  const names = { off: "Off", ready: "Ready (no phone connected)", pairing: "Pairing open", connected: "Connected", playing: "Playing" };
  let now = names[b.state] || b.state;
  if (b.device) now += ": " + esc(b.device);
  if (b.pairing_left) now += ` <span style="color:var(--mute)">pairing open, ${b.pairing_left} s left</span>`;
  $("#bt-now").innerHTML = now;
  $("#bt-codec").textContent = b.codec || "none";
  $("#bt-pair").textContent = b.pairing_left ? "Stop pairing" : "Pair a phone";
  $("#bt-pair").disabled = !b.on;
  $("#bt-pair").title = b.on ? "" : "Turn Bluetooth audio on (and save) first";
  if (!b.on && !b.pairing_left) $("#bt-msg").textContent = "Bluetooth audio is off: turn it on and save to pair a phone";
  else if ($("#bt-msg").textContent.startsWith("Bluetooth audio is off")) $("#bt-msg").textContent = "";
  let h = "";
  for (const p of b.paired)
    h += stat(p.name || "A phone", esc(p.addr) + ` <button type="button" class="bt-forget" data-addr="${esc(p.addr)}">Forget</button>`);
  $("#bt-paired").innerHTML = h || stat("Paired", "none yet");
}

function mhz(khz) { return Math.round(khz / 1000) + " MHz"; }
function volts(uv) { return (uv / 1e6).toFixed(2) + " V"; }
function renderSystem(s, temp) {
  $("#system-sec").classList.toggle("hidden", !s);
  if (!s) return;
  const sub = t => ` <span style="color:var(--mute)">${t}</span>`;
  let h = stat("CPU speed", mhz(s.cpu_khz) + sub(`range ${mhz(s.cpu_min_khz)}\u2013${mhz(s.cpu_max_khz)}, ${esc(s.governor)}`));
  if (s.vproc_uv > 0)
    h += stat("CPU voltage", volts(s.vproc_uv) + sub(`allowed ${volts(s.vproc_min_uv)}\u2013${volts(s.vproc_max_uv)}`));
  if (temp !== undefined)
    h += stat("SoC temperature", temp.toFixed(1) + " \u00b0C" +
      sub((s.throttle_mc ? `slows down at ${s.throttle_mc / 1000} \u00b0C` : "") +
          (s.critical_mc ? `, switches off at ${s.critical_mc / 1000} \u00b0C` : "")));
  const capped = s.cap_khz > 0 && s.cap_khz < s.cpu_max_khz;
  if (s.cooling_state !== undefined || capped)
    h += stat("Thermal throttling", s.cooling_state > 0 || capped ?
      `<span class="dot off"></span>Active: limited to ${mhz(s.cap_khz)}` + (s.cooling_state > 0 ? sub(`step ${s.cooling_state} of ${s.cooling_max}`) : "") :
      `<span class="dot on"></span>None` + sub(`up to ${mhz(s.cpu_max_khz)} allowed`));
  if (s.load !== undefined) h += stat("Load", s.load.toFixed(2) + sub("average of the last minute, 4 cores"));
  $("#system").innerHTML = h;
}
function stat(k, v) { return `<div class="stat"><div class="k">${esc(k)}</div><div class="v">${v}</div></div>`; }
function dot(on, yes, no) { return `<span class="dot ${on ? "on" : "off"}"></span>${esc(on ? yes : no)}`; }
function dur(s) { const h = Math.floor(s / 3600), m = Math.floor(s % 3600 / 60); return h ? `${h} h ${m} min` : `${m} min`; }

async function loadStatus() {
  let d;
  try { d = await (await fetch("/api/status")).json(); } catch (e) { $("#status").innerHTML = stat("Status", "not reachable"); return; }
  $("#title").textContent = d.name;
  document.title = d.name + " · sendspin-link";
  $("#subtitle").textContent = `sendspin-link ${d.version} · ${d.hostname}${d.ip ? " · " + d.ip : ""}`;
  let h = stat("Music Assistant", dot(d.connected, d.synced ? "Connected" : "Connected, syncing", "Not connected"));
  if (d.mdns_conflict) h += stat("Name conflict", `<span style="color:var(--bad)">${esc(d.mdns_conflict)}</span>` +
    ` <span style="color:var(--mute)">rename one of them (Player name, or the host name under Network)</span>`);
  h += stat("Playing", d.playing ? esc(d.format) : "Idle");
  h += stat("Volume", d.muted ? "Muted" : d.volume + " %");
  ctlState = d;
  if (document.activeElement !== $("#ctl-vol")) { $("#ctl-vol").value = d.volume; $("#ctl-vol-n").textContent = d.volume; }
  $("#ctl-mute").textContent = d.muted ? "Unmute" : "Mute";
  if (caps.hw) {
    h += stat("Input", esc(d.input) + (d.streaming ? " · streaming" : "") +
      (d.no_pcm ? ` <span style="color:var(--warn)">no PCM signal (nothing, or Dolby/DTS): muted</span>` : ""));
    h += stat("Input signal", dot(d.signal, "Present", "None") + ` <span style="color:var(--mute)">${d.level.toFixed(0)} dBFS, peak ${d.peak.toFixed(0)} dBFS</span>` +
      (d.clipping ? ` <span style="color:var(--bad)">clipping: lower the RCA input gain (or the source)</span>` : ""));
    h += stat("Headphones", d.headphones ? "Plugged in" : "Not plugged in");
  }
  if (d.iface) h += stat("Connection", d.iface === "wlan0" ?
    "Wi-Fi \u00b7 " + esc(d.wifi_ssid || "") + (d.wifi_security ? " \u00b7 " + esc(d.wifi_security) : "") +
    (d.wifi_signal ? " \u00b7 " + d.wifi_signal + " dBm" : "") : "Ethernet");
  if (d.ip6 && d.ip6.length) h += stat("IPv6", d.ip6.map(esc).join("<br>"));
  h += stat("Sync delay", d.delay_ms + " ms");
  if (caps.hw) {
    const glitches = (n, what) => n + " " + what + (n === 1 ? "" : "s");
    let a = glitches(d.underruns, "underrun") + (d.out_stalls ? ", " + glitches(d.out_stalls, "stall") : "");
    let c = glitches(d.overruns, "overrun") + (d.in_stalls ? ", " + glitches(d.in_stalls, "stall") : "");
    h += stat("Audio glitches", "Output: " + a + ` <span style="color:var(--mute)">line-in: ${c}; since the player started</span>`);
  }
  h += stat("Up", dur(d.uptime) + (d.last_restart ? ` <span style="color:var(--mute)">player started: ${esc(d.last_restart)}</span>` : ""));
  if (caps.kernel) h += stat("Kernel", esc(caps.kernel));
  $("#status").innerHTML = h;
  $("#ap-sec").classList.toggle("hidden", !d.setup_ap);
  renderBt(d.bluetooth);
  renderSystem(d.system, d.soc_temp);
  $("#level-now").textContent = d.level.toFixed(0);
  if (d.clock_text) {
    $("#clock-now").textContent = d.clock_text;
    if ($("#improv-now")) $("#improv-now").textContent = d.improv ? d.improv[0].toUpperCase() + d.improv.slice(1) : "?";
    $("#clock-src").textContent = d.clock_source === "Home Assistant" && d.clock_set ?
      "Home Assistant (" + Math.max(0, Math.round((d.clock - d.clock_set) / 60)) + " min ago)" : (d.clock_source || "?");
  }
  const pr = d.pairing || {};
  $("#pair-state").innerHTML = dot(pr.paired, "Yes", "No");
  $("#pair-last").textContent = pr.last || "none";
  const pb = $("#pair-banner");
  if (pr.window) { pb.style.display = "block"; pb.innerHTML = "<b>A server asks to pair.</b> Press the Link's action button to allow it (only if you started it)."; }
  else if (pr.code) { pb.style.display = "block"; pb.innerHTML = "<b>Pairing code: " + esc(pr.code) + "</b> &mdash; type it into Music Assistant."; }
  else pb.style.display = "none";
  $("#ha-card").classList.toggle("hidden", !d.ha_api);
  if (d.ha_api) {
    $("#ha-node").textContent = d.ha_node;
    $("#ha-key").innerHTML = dot(d.ha_key, "Yes, key set", "Not yet");
    $("#ha-clients").textContent = d.ha_clients;
  }
  const left = d.net_pending || 0;
  $("#confirm-banner").style.display = left > 0 ? "block" : "none";
  $("#confirm-left").textContent = left;
}

$$("form").forEach(f => f.addEventListener("submit", async ev => {
  ev.preventDefault();
  syncShown();
  const m = $(".msg", f), data = {};
  $$("[name]", f).forEach(e => { data[e.name] = e.value; });
  if (f.id === "net-form" && data.mode === "dhcp") { delete data.address; delete data.gateway; delete data.dns; }
  msg(m, "Saving…");
  try {
    let r = await post(f.dataset.api, data);
    if (r.press) r = await viaButton(r, m);   // (the first page password waits for the Link's button)
    if (!r.ok) { msg(m, r.errors || "Not saved", "err"); return; }
    if (f.id === "net-form") { netApplied(m, r); return; }
    if (r.restart) { msg(m, "Saved. The player restarts…", "warn"); waitBack(m); }
    else msg(m, "Saved.", "ok");
    if (f.id === "pw-form") loadSettings();
  } catch (e) { msg(m, "Not saved: " + e.message, "err"); }
}));

function netApplied(m, r) {
  if (r.unchanged) { msg(m, "Nothing changed.", "ok"); return; }
  const url = r.url;
  m.innerHTML = `Applied. Open <a href="${esc(url)}">${esc(url)}</a> within ${r.confirm_within} s and press
    "Keep these settings", or the previous settings come back.` + (r.dhcp ? " With DHCP the address comes from your router; the mDNS name above works where your computer supports it." : "");
  m.className = "msg warn";
}

async function waitBack(m) {
  await new Promise(r => setTimeout(r, 2500));
  for (let i = 0; i < 30; i++) {
    try { const r = await fetch("/api/status"); if (r.ok) { msg(m, "Saved; the player is back.", "ok"); loadSettings(); return; } } catch (e) {}
    await new Promise(r => setTimeout(r, 1000));
  }
  msg(m, "The player has not come back yet. Reload the page in a moment.", "err");
}

$("#nopw-hide").addEventListener("click", () => {
  localStorage.setItem("nopw-hidden", "1");
  $("#nopw-banner").style.display = "none";
});
$("#confirm-btn").addEventListener("click", async () => {
  try { await post("/api/network/confirm", {}); $("#confirm-banner").style.display = "none"; loadSettings(); }
  catch (e) { alert("Not confirmed: " + e.message); }
});
// The setup access point's join: a press of the button first (a set-up Link without a password), or a job at once;
// either way the answer comes in the status (press_done)
async function viaJob(r, m) {
  if (r.press) return viaButton(r, m);
  if (!r.job) return r;
  msg(m, "Joining (this can take up to two minutes)\u2026", "warn");
  const end = Date.now() + 180000;
  while (Date.now() < end) {
    await sleep(1000);
    try {
      const d = await (await fetch("/api/status")).json();
      if (d.press_done && d.press_done.id === r.job) return d.press_done.result;
    } catch (e) { /* the access point may be busy for a moment */ }
  }
  return { ok: false, errors: "No answer: look for the Link on your Wi-Fi, or try again." };
}
$("#ap-form").addEventListener("submit", async ev => {
  ev.preventDefault();
  const m = $("#ap-msg");
  try {
    let r = await post("/api/setup/join", { wifi_ssid: $("#ap_ssid").value, wifi_password: $("#ap_password").value });
    r = await viaJob(r, m);
    if (r.ok) msg(m, "Joined. Put your phone back on that Wi-Fi and open " + (r.url || "the Link's address") + " .", "ok");
    else msg(m, "Not joined: " + (r.errors || "?"), "bad");
  } catch (e) { msg(m, "Not joined: " + e.message, "bad"); }
});
$("#ap-scan").addEventListener("click", async () => {
  const box = $("#ap-list"), b = $("#ap-scan");
  b.disabled = true; b.textContent = "Scanning\u2026";
  try {
    const d = await post("/api/wifi/scan", {});
    box.innerHTML = "";
    if (!d.networks || !d.networks.length) box.textContent = d.errors || "No networks found.";
    for (const n of d.networks || []) {
      const r = document.createElement("button");
      r.type = "button"; r.className = "plain";
      r.style.cssText = "display:block;margin:3px 0;text-align:left;width:100%;max-width:320px";
      r.textContent = n.ssid + "   " + n.signal + " dBm";
      r.addEventListener("click", () => { $("#ap_ssid").value = n.ssid; box.classList.add("hidden"); $("#ap_password").focus(); });
      box.appendChild(r);
    }
    box.classList.remove("hidden");
  } catch (e) { box.textContent = "Scan failed: " + e.message; box.classList.remove("hidden"); }
  b.disabled = false; b.textContent = "Scan";
});
$("#wifi-scan").addEventListener("click", async () => {
  const box = $("#wifi-list"), b = $("#wifi-scan");
  b.disabled = true; b.textContent = "Scanning\u2026";
  try {
    const d = await post("/api/wifi/scan", {});
    box.innerHTML = "";
    if (!d.networks || !d.networks.length) box.textContent = d.errors || "No networks found.";
    for (const n of d.networks || []) {
      const r = document.createElement("button");
      r.type = "button"; r.className = "plain";
      r.style.cssText = "display:block;margin:3px 0;text-align:left;width:100%;max-width:320px";
      r.textContent = n.ssid + "   " + n.signal + " dBm \u00b7 " + (n.freq >= 5000 ? "5" : "2.4") + " GHz \u00b7 " +
                      (n.security === "open" ? "open" : n.security.toUpperCase());
      r.addEventListener("click", () => {
        $("#wifi_ssid").value = n.ssid; $("#wifi_open").value = n.security === "open" ? "on" : "off";
        box.classList.add("hidden"); syncShown(); $("#wifi_password").focus();
      });
      box.appendChild(r);
    }
    box.classList.remove("hidden");
  } catch (e) { box.textContent = "Scan failed: " + e.message; box.classList.remove("hidden"); }
  b.disabled = false; b.textContent = "Scan";
});
$("#wifi-test").addEventListener("click", async () => {
  const m = $("#wifi-test-msg");
  msg(m, "Testing\u2026 (up to a minute)");
  try {
    const r = await post("/api/wifi/test", { wifi_ssid: $("#wifi_ssid").value, wifi_password: $("#wifi_password").value,
                                            wifi_open: $("#wifi_open").value });
    msg(m, r.ok ? "Works: " + r.text : "Not working: " + r.text, r.ok ? "ok" : "err");
  } catch (e) { msg(m, e.message, "err"); }
});
$("#ha-forget").addEventListener("click", async () => {
  if (!confirm("Forget Home Assistant's key?\n\nHome Assistant's current connection stops working until the Link is " +
               "added again (or Home Assistant re-adopts it).")) return;
  const m = $("#ha-msg");
  try {
    const r = await viaButton(await post("/api/esphome/forget", {}), m);
    msg(m, r.ok ? "Forgotten." : (r.errors || "Not done."), r.ok ? "ok" : "err");
    loadStatus();
  }
  catch (e) { msg(m, e.message, "err"); }
});
// Control: as the knob and the button do (the Link's main loop carries it out)
let ctlState = {};
async function control(data) {
  try {
    const r = await post("/api/control", data);
    msg($("#ctl-msg"), r.ok ? "" : (r.errors || "Not done"), r.ok ? "" : "err");
    setTimeout(loadStatus, 400);
  } catch (e) { msg($("#ctl-msg"), e.message, "err"); }
}
$("#ctl-vol").addEventListener("input", () => { $("#ctl-vol-n").textContent = $("#ctl-vol").value; });
$("#ctl-vol").addEventListener("change", () => control({ action: "volume", volume: $("#ctl-vol").value }));
$("#ctl-mute").addEventListener("click", () => control({ action: ctlState.muted ? "unmute" : "mute" }));
$("#ctl-prev").addEventListener("click", () => control({ action: "previous" }));
$("#ctl-next").addEventListener("click", () => control({ action: "next" }));
$("#ctl-play").addEventListener("click", () => control({ action: ctlState.playing ? "pause" : "play" }));
$("#tone-btn").addEventListener("click", async () => {
  const m = $("#tone-msg");
  try {
    const r = await post("/api/test-tone", {});
    msg(m, r.ok ? "Playing: left, right, then the sub (" + r.seconds + " s)" : (r.errors || "Not played"), r.ok ? "ok" : "err");
  } catch (e) { msg(m, e.message, "err"); }
});
// Bluetooth audio: pairing, and forgetting a phone
$("#bt-pair").addEventListener("click", async () => {
  try {
    const r = await post("/api/bluetooth", { action: btState.pairing_left ? "stop_pairing" : "pair" });
    msg($("#bt-msg"), r.ok ? (r.seconds ? "Pick the Link in the phone's Bluetooth settings now" : "") : (r.errors || "Not done"), r.ok ? "ok" : "err");
    setTimeout(loadStatus, 300);
  } catch (e) { msg($("#bt-msg"), e.message, "err"); }
});
$("#bt-paired").addEventListener("click", async (ev) => {
  const b = ev.target.closest(".bt-forget");
  if (!b || !confirm("Forget " + b.dataset.addr + "? It must be paired again to play here.")) return;
  try {
    const r = await post("/api/bluetooth", { action: "forget", addr: b.dataset.addr });
    msg($("#bt-msg"), r.ok ? "Forgotten (forget the Link on the phone too)" : (r.errors || "Not done"), r.ok ? "ok" : "err");
    setTimeout(loadStatus, 300);
  } catch (e) { msg($("#bt-msg"), e.message, "err"); }
});
// Backup and restore
$("#backup-btn").addEventListener("click", async () => {
  // fetched with the page's header (another site cannot have a browser fetch it), then saved as a file
  try {
    const r = await fetch("/api/backup" + ($("#backup-secrets").checked ? "?secrets=1" : ""), { headers: { "X-Sendspin-Link": "1" } });
    if (!r.ok) throw new Error(r.status + " " + (await r.text()));
    const a = document.createElement("a");
    a.href = URL.createObjectURL(await r.blob());
    a.download = "sendspin-link-backup.txt";
    a.click();
    setTimeout(() => URL.revokeObjectURL(a.href), 10000);
  } catch (e) { msg($("#restore-msg"), "No backup: " + e.message, "err"); }
});
$("#restore-btn").addEventListener("click", async () => {
  const m = $("#restore-msg"), f = $("#restore-file").files[0];
  if (!f) { msg(m, "Choose a backup file first.", "err"); return; }
  if (f.size > 5000) { msg(m, "That is not a backup (too large).", "err"); return; }
  msg(m, "Restoring\u2026");
  try {
    const r = await post("/api/restore", { backup: await f.text(), network: $("#restore-net").checked ? "on" : "off" });
    if (!r.ok) { msg(m, r.errors || "Not restored", "err"); return; }
    let t = "Restored." + (r.skipped ? " Left out (not in this version): " + r.skipped + "." : "") + (r.note ? " " + r.note : "") +
      (r.kept ? " The backup is from another Link, so this one kept its own " + r.kept + "." : "") +
      (r.password_skipped ? " The backup's page password was not taken: give the page a password under Password (the Link's button confirms it)." : "");
    if (r.network && !r.network.ok) t += " The network settings were not applied: " + (r.network.errors || "?");
    msg(m, t, r.network && !r.network.ok ? "warn" : "ok");
    if (r.network && r.network.ok && !r.network.unchanged) netApplied($("#restore-msg"), r.network);
    if (r.restart) waitBack(m); else loadSettings();
  } catch (e) { msg(m, "Not restored: " + e.message, "err"); }
});

// Updates
let updLatest = "";
$("#upd-check").addEventListener("click", async () => {
  const m = $("#upd-msg"), b = $("#upd-install");
  msg(m, "Asking GitHub\u2026");
  b.classList.add("hidden");
  try {
    const r = await post("/api/update/check", {});
    if (!r.ok) { msg(m, r.errors || "Could not check", "err"); return; }
    updLatest = r.latest;
    if (r.compare === "same") msg(m, "Up to date: " + r.latest + " is the latest release.", "ok");
    else if (r.compare === "ahead") msg(m, "This build is newer than the latest release (" + r.latest + ").", "ok");
    else { msg(m, "The latest release is " + r.latest + ".", "warn"); b.textContent = "Install " + r.latest; b.classList.remove("hidden"); }
  } catch (e) { msg(m, e.message, "err"); }
});
async function updAction(url, what, body) {
  const m = $("#upd-msg");
  msg(m, what + "\u2026 (the player restarts into it)");
  try {
    let r = body ? await (await fetch(url, { method: "POST", headers: { "X-Sendspin-Link": "1",
      "Content-Type": "application/octet-stream" }, body })).json() : await post(url, {});
    r = await viaButton(r, m);
    if (!r.ok) { msg(m, r.errors || "Not done", "err"); return; }
    msg(m, (r.version ? r.version + " is in place; restarting" : "Restarting") + "\u2026", "warn");
    waitBack(m);
  } catch (e) { msg(m, e.message, "err"); }
}
$("#upd-install").addEventListener("click", () => {
  if (confirm("Install " + updLatest + "?\n\nThe player restarts into it (music stops for a few seconds).")) updAction("/api/update/install", "Downloading " + updLatest);
});
$("#upd-back").addEventListener("click", () => {
  if (confirm($("#upd-back").textContent + "?\n\nThe player restarts into it.")) updAction("/api/update/rollback", "Going back");
});
$("#upd-upload").addEventListener("click", () => {
  const f = $("#upd-file").files[0];
  if (!f) { msg($("#upd-msg"), "Choose a file first.", "err"); return; }
  if (confirm("Install " + f.name + "?\n\nIt is checked first (a program for the Link that runs); then the player restarts into it."))
    updAction("/api/update/upload", "Uploading " + f.name, f);
});

$("#diag-btn").addEventListener("click", async () => {
  try {
    const r = await fetch("/api/diagnostics", { headers: { "X-Sendspin-Link": "1" } });
    if (!r.ok) throw new Error(r.status + " " + (await r.text()));
    const a = document.createElement("a");
    a.href = URL.createObjectURL(await r.blob());
    a.download = "sendspin-link-diagnostics.txt";
    a.click();
    setTimeout(() => URL.revokeObjectURL(a.href), 10000);
  } catch (e) { msg($("#maint-msg"), "No diagnostics: " + e.message, "err"); }
});
$("#log-btn").addEventListener("click", async () => {
  const p = $("#log");
  p.classList.remove("hidden");
  p.textContent = await (await fetch("/api/log")).text();
  p.scrollTop = p.scrollHeight;
});
$("#restart-btn").addEventListener("click", async () => {
  const m = $("#maint-msg");
  try { await post("/api/restart", {}); msg(m, "Restarting…", "warn"); waitBack(m); } catch (e) { msg(m, e.message, "err"); }
});
$("#factory-btn").addEventListener("click", async () => {
  if (!confirm("Factory reset?\n\nEverything goes back to the defaults: all settings, this page's password, the " +
      "network (Ethernet with DHCP; the Wi-Fi forgotten) and the host name. Music Assistant sees a new player and " +
      "Home Assistant has to add the Link again. The software and its log stay.\n\nDownload a backup first if you " +
      "may want the settings back.")) return;
  const m = $("#maint-msg");
  try {
    const r = await viaButton(await post("/api/factory-reset", { confirm: "erase" }), m);
    if (!r.ok) { msg(m, r.errors || "Not done", "err"); return; }
    if (r.restarting) { msg(m, "Resetting. The Link comes back on Ethernet with DHCP under its default name.", "warn"); return; }
    m.innerHTML = `Resetting. The Link comes back on Ethernet with DHCP as <a href="${esc(r.url)}">${esc(r.url)}</a>.`;
    m.className = "msg warn";
  } catch (e) { msg(m, e.message, "err"); }
});
$("#reboot-btn").addEventListener("click", async () => {
  if (!confirm(caps.reboot_returns ?
      "Reboot the Link?\n\nIt restarts straight back into sendspin-link (about 10–15 s). Only a power cut needs the " +
      "tethered boot again." :
      "Reboot the Link?\n\nkexec is not available, so it comes back as stock Alexa: the tethered boot " +
      "(a short press of the action button while powering it on) is needed to get back to sendspin-link.")) return;
  const m = $("#maint-msg");
  try { await post("/api/reboot", {}); msg(m, "Rebooting.", "warn"); } catch (e) { msg(m, e.message, "err"); }
});
document.addEventListener("input", syncShown);
document.addEventListener("change", syncShown);

loadSettings().then(loadStatus);
setInterval(loadStatus, 2000);
</script>
</body>
</html>
)HTML";
