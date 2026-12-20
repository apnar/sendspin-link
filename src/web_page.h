// sendspin-link: the settings page (web_ui.h serves it at /).  One file, no external resources: the Link may
// have no route to the internet, and nothing should load from elsewhere.  Six tabs (the hash picks one; a hash naming
// an element opens the tab that holds it); on the setup Wi-Fi network only "Set up Wi-Fi" shows.  The details of each
// setting are in docs/settings.md: the help here stays to a line.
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
#tabs { display:flex; flex-wrap:wrap; gap:4px; position:sticky; top:0; z-index:1; background:var(--bg); padding:8px 0 6px; border-bottom:1px solid var(--line); }
#tabs a { padding:7px 12px; border-radius:6px; text-decoration:none; color:var(--fg); white-space:nowrap; }
#tabs a[aria-current] { background:var(--card); color:var(--accent); font-weight:600; box-shadow:inset 0 -2px var(--accent); }
#tabs a.dirty::after { content:""; display:inline-block; width:7px; height:7px; border-radius:50%; background:var(--warn); margin-left:6px; vertical-align:2px; }
@media (min-width:1000px) {
  header, main { max-width:1060px; }
  #layout { display:flex; gap:20px; align-items:flex-start; }
  #tabs { flex-direction:column; width:170px; flex:none; top:12px; border-bottom:0; margin-top:14px; }
  #tabs a[aria-current] { box-shadow:inset 3px 0 var(--accent); }
  #panes { flex:1; min-width:0; }
}
section { background:var(--card); border:1px solid var(--line); border-radius:10px; padding:16px 18px; margin:14px 0; }
section h2 { font-size:16px; margin:0 0 4px; }
p.note { color:var(--mute); margin:0 0 12px; font-size:13.5px; }
p.note.after { margin:8px 0 0; }
.grid { display:grid; grid-template-columns:repeat(auto-fill, minmax(190px, 1fr)); gap:10px 18px; margin-bottom:6px; }
.stat .k { color:var(--mute); font-size:12.5px; text-transform:uppercase; letter-spacing:.04em; }
.stat .v { font-size:16px; font-variant-numeric:tabular-nums; }
.row { display:grid; grid-template-columns:220px 1fr; gap:6px 16px; align-items:start; padding:8px 0; border-top:1px solid var(--line); }
.row:first-of-type { border-top:0; }
.row label { font-weight:500; padding-top:6px; }
.row .help { color:var(--mute); font-size:13px; margin-top:3px; }
.rs { display:inline-block; font-weight:400; font-size:11.5px; color:var(--warn); border:1px solid var(--warn); border-radius:4px; padding:0 4px; margin-left:4px; vertical-align:1px; }
details { border-top:1px solid var(--line); padding-top:6px; margin-top:4px; }
summary { cursor:pointer; color:var(--accent); padding:4px 0; font-size:14px; }
details .row:first-of-type { border-top:0; }
input[type=text], input[type=number], input[type=password], select, textarea { font:inherit; color:inherit; background:var(--bg); border:1px solid var(--line); border-radius:6px; padding:6px 8px; width:100%; max-width:320px; }
textarea { max-width:100%; font-family:ui-monospace,monospace; font-size:.85em; }
input.narrow { max-width:100px; }
input.cc { max-width:70px; text-transform:uppercase; }
input[type=range] { width:100%; max-width:320px; accent-color:var(--accent); }
output { font-variant-numeric:tabular-nums; }
.actions { display:flex; gap:10px; align-items:center; margin-top:12px; flex-wrap:wrap; }
.actions.top0 { margin-top:0; }
button { font:inherit; border:1px solid var(--accent); background:var(--accent); color:#fff; border-radius:6px; padding:7px 14px; cursor:pointer; }
@media (prefers-color-scheme: dark) { button { color:#0b2522; } }
button.plain { background:transparent; color:var(--accent); }
button:disabled { opacity:.4; cursor:not-allowed; }
button.danger { border-color:var(--bad); background:transparent; color:var(--bad); }
button.ml { margin-left:6px; }
button.pick { display:block; margin:3px 0; text-align:left; width:100%; max-width:320px; }
@media (pointer:coarse) { button { min-height:44px; } }
.msg { font-size:13.5px; }
.note.warn { color:var(--warn); }
.msg.ok { color:var(--ok); } .msg.err { color:var(--bad); white-space:pre-line; } .msg.warn { color:var(--warn); }
.t-mute { color:var(--mute); } .t-bad { color:var(--bad); } .t-warn { color:var(--warn); }
.dot { display:inline-block; width:9px; height:9px; border-radius:50%; background:var(--mute); margin-right:6px; vertical-align:1px; }
.dot.on { background:var(--ok); } .dot.off { background:var(--bad); }
.banner { border:1px solid var(--warn); color:var(--warn); background:transparent; border-radius:10px; padding:12px 16px; margin:14px 0; }
.banner b { color:var(--fg); }
pre { background:var(--bg); border:1px solid var(--line); border-radius:6px; padding:10px; max-height:420px; overflow:auto; font-size:12px; white-space:pre-wrap; word-break:break-all; }
a { color:var(--accent); }
.hidden, .tab-off, .nocap { display:none !important; }
body.ap #layout, body.ap .banner { display:none !important; }
@media (max-width:600px) { .row { grid-template-columns:1fr; } .row label { padding-top:0; } }
</style>
</head>
<body>
<header><h1 id="title">Echo Link</h1><span class="sub" id="subtitle">sendspin-link</span></header>
<main>

<div class="banner hidden" id="nopw-banner" role="alert">
  <b>This page has no password.</b> Anyone on your network can change the Link's settings, its network and its
  updates. Set one under <a href="#web_password">Password</a>.
  <div class="actions"><button class="plain" id="nopw-hide">Hide this in this browser</button></div>
</div>

<div class="banner hidden" id="confirm-banner" role="alert">
  <b>New network settings are on trial.</b> They go back to the previous ones in <span id="confirm-left">?</span> s
  unless you confirm them from here.
  <div class="actions"><button id="confirm-btn">Keep these settings</button><span class="msg" id="confirm-msg"></span></div>
</div>

<div class="banner hidden" id="pair-banner" role="alert"></div>

<section id="ap-sec" class="hidden">
  <h2>Set up Wi-Fi</h2>
  <p class="note">The Link has no network and offers this page on its own Wi-Fi. Pick your Wi-Fi and give its
  password: the Link joins it, and this network goes away a minute later. Then put your phone back on your Wi-Fi.</p>
  <form id="ap-form">
    <div class="row"><label for="ap_ssid">Wi-Fi network</label>
      <div><input type="text" id="ap_ssid" maxlength="32" autocomplete="off">
        <button type="button" class="plain ml" id="ap-scan">Scan</button>
        <div id="ap-list" class="hidden"></div></div></div>
    <div class="row"><label for="ap_password">Password</label>
      <div><input type="password" id="ap_password" maxlength="63" autocomplete="off">
      <div class="help">Empty for an open network.</div></div></div>
    <div class="actions"><button>Join</button><span class="msg" id="ap-msg"></span></div>
  </form>
</section>

<div id="layout">
<nav id="tabs" aria-label="Settings">
  <a href="#home">Home</a><a href="#sound">Sound</a><a href="#inputs">Inputs</a><a href="#device">Device</a><a href="#network">Network</a><a href="#system">System</a>
</nav>
<div id="panes">

<!-- Home -->
<section data-tab="home">
  <h2>Now</h2>
  <div class="row"><label for="ctl-vol">Volume</label>
    <div><input type="range" id="ctl-vol" min="0" max="100" step="1"> <output id="ctl-vol-n">?</output>%
    <button type="button" class="plain ml" id="ctl-mute">Mute</button></div></div>
  <div class="row"><label>Playback</label>
    <div><button type="button" class="plain" id="ctl-prev">&#9198; Previous</button>
    <button type="button" class="plain" id="ctl-play">&#9199; Play / pause</button>
    <button type="button" class="plain" id="ctl-next">Next &#9197;</button> <span class="msg" id="ctl-msg"></span></div></div>
  <div class="grid" id="status"></div>
</section>

<section data-tab="home" class="hw" id="input-sec">
  <h2>Input</h2>
  <form data-api="/api/settings">
    <div class="row"><label for="input">Input</label>
      <div><select id="input" name="input" data-live>
        <option value="auto">Automatic</option><option value="rca">RCA (analog)</option>
        <option value="optical">Optical</option><option value="coax">Coaxial</option></select>
      <div class="help">Automatic: a digital input while its cable is in, otherwise RCA. Applies at once.</div></div></div>
    <div class="row" id="prio-row"><label for="auto_priority">With both digital inputs plugged</label>
      <div><select id="auto_priority" name="auto_priority" data-live><option value="optical">Optical first</option><option value="coax">Coaxial first</option></select></div></div>
    <div class="actions"><span class="msg"></span></div>
  </form>
</section>

<section data-tab="home" class="hidden" id="bt-home">
  <h2>Bluetooth</h2>
  <div class="grid"><div class="stat"><div class="k">Now</div><div class="v" id="bt-now">?</div></div>
    <div class="stat"><div class="k">Stream</div><div class="v" id="bt-codec">none</div></div></div>
  <div class="actions"><button type="button" class="plain" id="bt-pair">Pair a phone</button><span class="msg" id="bt-msg"></span></div>
  <p class="note after hidden" id="bt-off">Bluetooth audio is off: turn it on under <a href="#bluetooth_audio">Inputs</a> to pair a phone.</p>
</section>

<!-- Sound -->
<section data-tab="sound" class="hw">
  <h2>Volume</h2>
  <form data-api="/api/settings">
    <div class="row"><label for="max_volume">Maximum volume</label>
      <div><input type="range" id="max_volume" name="max_volume" min="10" max="100" step="1"> <output data-show="max_volume"></output>%
      <div class="help">The player's 100 % plays at this level on the volume-controlled outputs.</div></div></div>
    <div class="row"><label for="startup_volume_mode">Volume at start</label>
      <div><select id="startup_volume_mode"><option value="last">The last volume</option><option value="fixed">A fixed volume</option></select>
      <input type="number" id="startup_volume_n" min="0" max="100" class="narrow hidden"> <span id="startup_volume_pct" class="hidden">%</span>
      <input type="hidden" id="startup_volume" name="startup_volume"></div></div>
    <div class="actions"><button>Save</button><span class="msg"></span></div>
  </form>
</section>

<section data-tab="sound" class="hw">
  <h2>Outputs</h2>
  <p class="note">The headphone jack follows the volume and plays only while plugged in. Muting silences every output.</p>
  <form data-api="/api/settings">
    <div class="row"><label for="line_out">RCA outputs</label>
      <div><select id="line_out" name="line_out"><option value="variable">Volume-controlled</option><option value="fixed">Fixed line level</option></select>
      <div class="help">Fixed: for an amplifier with its own volume control.</div></div></div>
    <div class="row" id="level-row"><label for="line_out_level">Fixed level</label>
      <div><input type="range" id="line_out_level" name="line_out_level" min="0" max="100" step="1"> <output data-show="line_out_level"></output>%
      <div class="help">100 %: Amazon's own level (3 dB below full scale).</div></div></div>
    <div class="row"><label for="digital_out">Optical/coax outputs</label>
      <div><select id="digital_out" name="digital_out"><option value="fixed">As the stream is</option><option value="variable">Volume-controlled</option></select>
      <div class="help">As the stream is: bit-exact, for a receiver or DAC with its own volume.</div></div></div>
    <div class="row"><label for="hp_mutes_rca">Headphones plugged in</label>
      <div><select id="hp_mutes_rca" name="hp_mutes_rca"><option value="off">The RCA outputs play on</option><option value="on">The RCA outputs and the sub go silent</option></select></div></div>
    <details><summary>Advanced</summary>
      <div class="row"><label for="hires">Maximum sample rate <span class="rs">restarts</span></label>
        <div><select id="hires" name="hires" data-restart><option value="96">Up to 96 kHz (a hi-res track at its own rate)</option><option value="48">Up to 48 kHz</option></select>
        <div class="help">48 kHz: for a digital receiver that cannot take 96 kHz.</div></div></div>
    </details>
    <div class="actions"><button>Save</button><span class="msg"></span></div>
  </form>
</section>

<section data-tab="sound" class="hw">
  <h2>Tone</h2>
  <p class="note">On the RCA outputs only. Each change applies at once.</p>
  <form data-api="/api/settings">
    <div class="row"><label for="bass">Bass</label>
      <div><input type="range" id="bass" name="bass" min="-12" max="12" step="1" data-live> <output data-show="bass"></output> dB</div></div>
    <div class="row"><label for="treble">Treble</label>
      <div><input type="range" id="treble" name="treble" min="-12" max="12" step="1" data-live> <output data-show="treble"></output> dB
      <div class="help">Shelves at 100 Hz and 8 kHz; a boost lowers the level first so nothing clips.</div></div></div>
    <div class="row"><label for="balance">Balance</label>
      <div><input type="range" id="balance" name="balance" min="-100" max="100" step="5" data-live> <output data-show="balance"></output>
      <div class="help">-100: left only; 100: right only.</div></div></div>
    <div class="row"><label for="rca_mono">Mono</label>
      <div><select id="rca_mono" name="rca_mono" data-live><option value="off">Stereo</option><option value="on">Mono (both outputs the same)</option></select></div></div>
    <div class="actions"><span class="msg"></span></div>
  </form>
</section>

<section data-tab="sound" class="hw">
  <h2>Subwoofer</h2>
  <form data-api="/api/settings">
    <div class="row"><label for="sub_out">Sub out</label>
      <div><select id="sub_out" name="sub_out" data-live><option value="lowpass">Low-pass (the Link's crossover)</option>
        <option value="full">Full range (the sub filters)</option><option value="off">Off</option></select>
      <div class="help">Left and right mixed to mono; its volume follows the RCA outputs. Each change applies at once.</div></div></div>
    <div class="row sub-row"><label for="sub_crossover">Crossover</label>
      <div><input type="range" id="sub_crossover" name="sub_crossover" min="40" max="200" step="5" data-live> <output data-show="sub_crossover"></output> Hz
      <div class="help">80 Hz suits most speakers; small speakers want more.</div></div></div>
    <div class="row sub-row"><label for="sub_level">Sub level</label>
      <div><input type="range" id="sub_level" name="sub_level" min="-12" max="12" step="1" data-live> <output data-show="sub_level"></output> dB
      <div class="help">Above 0 dB loud bass can clip near full volume: prefer the sub's own gain.</div></div></div>
    <div class="row sub-row"><label for="mains_highpass">RCA high-pass</label>
      <div><select id="mains_highpass" name="mains_highpass" data-live><option value="off">Off (full range)</option><option value="on">On, at the crossover</option></select>
      <div class="help">Takes the deep bass off the RCA outputs, for small speakers.</div></div></div>
    <details class="sub-row"><summary>Advanced</summary>
      <div class="row"><label for="sub_polarity">Sub polarity</label>
        <div><select id="sub_polarity" name="sub_polarity" data-live><option value="normal">Normal</option><option value="inverted">Inverted</option></select>
        <div class="help">Keep the one with more bass at the crossover.</div></div></div>
      <div class="row"><label for="sub_delay">Sub delay</label>
        <div><input type="range" id="sub_delay" name="sub_delay" min="0" max="10" step="1" data-live> <output data-show="sub_delay"></output> ms
        <div class="help">About 1 ms for each 34 cm the sub is nearer to you than the speakers.</div></div></div>
    </details>
    <div class="actions"><span class="msg"></span></div>
  </form>
  <div class="actions"><button type="button" class="plain" id="tone-btn">Play a test tone</button>
    <span class="msg" id="tone-msg"></span></div>
  <p class="note after">While nothing plays: left, right, then 50 Hz for the sub, at the player's volume.</p>
</section>

<!-- Inputs -->
<section data-tab="inputs" class="hw">
  <h2>Line-in</h2>
  <p class="note">The input picked on <a href="#input">Home</a> streams to Music Assistant as a Live Input. Where it
  plays and its sync delay are set in Music Assistant.</p>
  <form data-api="/api/settings">
    <div class="row"><label for="line_in">Line-in streaming <span class="rs">restarts</span></label>
      <div><select id="line_in" name="line_in" data-restart><option value="on">On</option><option value="off">Off</option></select>
      <div class="help">Off: the Link is only a player.</div></div></div>
    <div class="row li-row" id="gain-row"><label for="line_in_gain">RCA input gain</label>
      <div><input type="range" id="line_in_gain" name="line_in_gain" min="-15" max="15" step="1"> <output data-show="line_in_gain"></output> dB
      <div class="help">+8 dB is Amazon's. Lower it when Home shows clipping. A turntable needs a phono preamp.</div></div></div>
    <div class="row li-row"><label for="monitor">Play the input here</label>
      <div><select id="monitor" name="monitor"><option value="off">Off</option><option value="no_server">While Music Assistant is away</option><option value="idle">Whenever nothing else plays</option></select>
      <div class="help">Plays the input on the Link's outputs directly, with little delay; Music Assistant takes over at once.</div></div></div>
    <details class="li-row"><summary>Advanced</summary>
      <div class="row"><label for="line_in_bits">Line-in bit depth <span class="rs">restarts</span></label>
        <div><select id="line_in_bits" name="line_in_bits" data-restart><option value="24">24-bit</option><option value="16">16-bit</option></select></div></div>
      <div class="row"><label for="signal_threshold">Signal threshold</label>
        <div><input type="range" id="signal_threshold" name="signal_threshold" min="-90" max="-10" step="1"> <output data-show="signal_threshold"></output> dBFS
        <div class="help">Louder counts as a signal. Now: <span id="level-now">?</span> dBFS.</div></div></div>
      <div class="row"><label for="signal_hold">Silence before "stopped"</label>
        <div><input type="number" id="signal_hold" name="signal_hold" min="1" max="600" class="narrow"> s
        <div class="help">Raise it for records, to cover the gaps between tracks.</div></div></div>
    </details>
    <div class="actions"><button>Save</button><span class="msg"></span></div>
  </form>
</section>

<section data-tab="inputs" class="hw" id="bt-sec">
  <h2>Bluetooth audio</h2>
  <p class="note">A phone plays to the Link as to a Bluetooth speaker. Pair it once from <a href="#bt-pair">Home</a>;
  the newest wins between the phone and Music Assistant.</p>
  <form data-api="/api/settings">
    <div class="row"><label for="bluetooth_audio">Bluetooth audio</label>
      <div><select id="bluetooth_audio" name="bluetooth_audio"><option value="off">Off</option><option value="on">On</option></select>
      <div class="help">On 2.4 GHz Wi-Fi the music may stutter; Ethernet or 5 GHz is best.</div></div></div>
    <div class="actions"><button>Save</button><span class="msg"></span></div>
  </form>
  <div class="grid" id="bt-paired"></div>
  <span class="msg" id="bt-forget-msg"></span>
</section>

<!-- Device -->
<section data-tab="device">
  <h2>Name</h2>
  <form data-api="/api/settings">
    <div class="row"><label for="name">Name <span class="rs">restarts</span></label>
      <div><input type="text" id="name" name="name" maxlength="63" data-restart>
      <div class="help">As Music Assistant and Home Assistant show it.</div></div></div>
    <div class="actions"><button>Save</button><span class="msg"></span></div>
  </form>
</section>

<section data-tab="device" class="hw">
  <h2>Knob and button</h2>
  <form data-api="/api/settings">
    <div class="row"><label for="knob_step">Knob sensitivity</label>
      <div><input type="range" id="knob_step" name="knob_step" min="1" max="10" step="1"> <output data-show="knob_step"></output>
      <div class="help">Volume points per step.</div></div></div>
    <div class="row"><label for="knob_target">Knob sets</label>
      <div><select id="knob_target" name="knob_target"><option value="player">This player's volume</option><option value="group">The whole group's volume</option></select></div></div>
    <div class="row"><label for="button">Action button</label>
      <div><select id="button" name="button"><option value="play_pause">Play / pause</option><option value="mute">Mute / unmute</option><option value="none">Nothing</option></select>
      <div class="help">Two presses skip to the next track, three go back. A live input mutes instead of pausing.</div></div></div>
    <div class="actions"><button>Save</button><span class="msg"></span></div>
  </form>
</section>

<section data-tab="device" class="hw">
  <h2>Lights</h2>
  <form data-api="/api/settings">
    <div class="row"><label for="led_brightness">Brightness</label>
      <div><input type="range" id="led_brightness" name="led_brightness" min="0" max="100" step="1" data-live> <output data-show="led_brightness"></output>%
      <div class="help">Applies at once.</div></div></div>
    <div class="row"><label for="led_volume">Show the volume</label>
      <div><select id="led_volume" name="led_volume"><option value="on">On the ring, for 2 s after a change</option><option value="off">Never (keep the ring dark)</option></select></div></div>
    <div class="row"><label for="status_light">Status light</label>
      <div><select id="status_light" name="status_light"><option value="off">Off (the button dark when idle)</option><option value="on">On: the button dim green while all is well</option></select></div></div>
    <div class="row"><label for="button_color">Button colour</label>
      <div><select id="button_color" name="button_color"><option value="off">Off</option><option value="on">The music's colour while it plays</option></select>
      <div class="help">From the cover art, as dim as the status light.</div></div></div>
    <div class="row"><label for="visualizer">Ring visualizer <span class="rs">restarts</span></label>
      <div><select id="visualizer" name="visualizer" data-restart><option value="off">Off</option><option value="level">The level (a bar)</option><option value="beat">The beat (a pulse)</option></select>
      <div class="help">The music on the ring while the Link plays.</div></div></div>
    <div class="actions"><button>Save</button><span class="msg"></span></div>
  </form>
</section>

<section data-tab="device">
  <h2>Music Assistant</h2>
  <p class="note">With Home Assistant, Music Assistant pairs by itself. Without it, add the player in Music Assistant and
  choose pairing by code: the code shows at the top of this page, and a press of the Link's action button allows it.</p>
  <div class="grid"><div class="stat"><div class="k">Paired session</div><div class="v" id="pair-state">?</div></div>
    <div class="stat"><div class="k">Last attempt</div><div class="v" id="pair-last">none</div></div></div>
  <div class="row hidden" id="pair-token-row"><label for="pair-token">Pairing token</label>
    <div><input type="text" id="pair-token" readonly>
    <div class="help">A secret: whoever has it can pair a server with this Link.</div></div></div>
</section>

<section data-tab="device" id="ha-card" class="hidden">
  <h2>Home Assistant</h2>
  <p class="note">The Link shows up in Home Assistant as an ESPHome device (<span id="ha-node"></span>): add it under
  Settings, Devices &amp; services. Music Assistant then pairs with it by itself.</p>
  <div class="grid"><div class="stat"><div class="k">Adopted</div><div class="v" id="ha-key">?</div></div>
    <div class="stat"><div class="k">Connections</div><div class="v" id="ha-clients">?</div></div></div>
  <div class="actions"><button class="danger" id="ha-forget">Forget Home Assistant's key</button><span class="msg" id="ha-msg"></span></div>
  <p class="note after">So a Home Assistant can adopt the Link again, for example after it was removed there.</p>
</section>

<!-- Network -->
<section data-tab="network" class="net">
  <h2>Network</h2>
  <p class="note">Changes are on trial: they go back after 90 seconds unless you open the page at the new address and
  keep them.</p>
  <form data-api="/api/network" id="net-form">
    <div class="row"><label for="hostname">Host name</label>
      <div><input type="text" id="hostname" name="hostname" maxlength="63">
      <div class="help">Also its mDNS name: <span id="mdns-name"></span></div></div></div>
    <div class="row"><label for="connection">Connection</label>
      <div><select id="connection" name="connection">
        <option value="auto">Automatic</option>
        <option value="ethernet">Ethernet only</option><option value="wifi">Wi-Fi only</option></select>
      <div class="help">Automatic: Ethernet while its cable is in, Wi-Fi otherwise.</div></div></div>
    <div class="row wifi-row"><label for="wifi_ssid">Wi-Fi network</label>
      <div><input type="text" id="wifi_ssid" name="wifi_ssid" maxlength="32" autocomplete="off">
        <button type="button" class="plain ml" id="wifi-scan">Scan</button>
        <div id="wifi-list" class="hidden"></div>
        <div class="help">WPA2, WPA3 or open. Empty: no Wi-Fi.</div></div></div>
    <div class="row wifi-row"><label for="wifi_open">Security</label>
      <div><select id="wifi_open" name="wifi_open"><option value="off">Password (WPA2 / WPA3)</option><option value="on">Open network</option></select></div></div>
    <div class="row wifi-row" id="wifi-pw-row"><label for="wifi_password">Wi-Fi password</label>
      <div><input type="password" id="wifi_password" name="wifi_password" maxlength="64" autocomplete="new-password"></div></div>
    <div class="row wifi-row"><label>Test</label>
      <div><button type="button" class="plain" id="wifi-test">Test Wi-Fi</button> <span class="msg" id="wifi-test-msg"></span>
        <div class="help">Joins it beside the connection in use, without switching over.</div></div></div>
    <div class="row"><label for="mode">IP settings</label>
      <div><select id="mode" name="mode"><option value="dhcp">Automatic (DHCP)</option><option value="static">Static</option></select></div></div>
    <div class="static-only">
      <div class="row"><label for="address">Address / prefix</label>
        <div><input type="text" id="address" name="address" placeholder="192.0.2.50/24"></div></div>
      <div class="row"><label for="gateway">Gateway</label>
        <div><input type="text" id="gateway" name="gateway" placeholder="192.0.2.1"></div></div>
      <div class="row"><label for="dns">DNS server</label>
        <div><input type="text" id="dns" name="dns" placeholder="the gateway"></div></div>
    </div>
    <details><summary>Advanced</summary>
      <div class="row"><label for="wifi_country">Wi-Fi country</label>
        <div><input type="text" id="wifi_country" name="wifi_country" maxlength="2" class="cc" autocomplete="off">
        <div class="help">Two letters, such as US or DE: the channels and power Wi-Fi may use.</div></div></div>
      <div class="row"><label for="ipv6">IPv6</label>
        <div><select id="ipv6" name="ipv6"><option value="on">On</option><option value="off">Off (IPv4 only)</option></select></div></div>
      <div class="row"><label for="ntp">Time servers</label>
        <div><input type="text" id="ntp" name="ntp">
        <div class="help">Separated by spaces; used while Home Assistant does not keep the clock.</div></div></div>
    </details>
    <div class="actions"><button>Apply (on trial)</button><span class="msg"></span></div>
  </form>
</section>

<section data-tab="network" class="net">
  <h2>Time</h2>
  <div class="grid"><div class="stat"><div class="k">Now on the Link</div><div class="v" id="clock-now">?</div></div>
    <div class="stat"><div class="k">Set by</div><div class="v" id="clock-src">?</div></div></div>
  <form data-api="/api/settings">
    <div class="row"><label for="time_source">Time source</label>
      <div><select id="time_source" name="time_source">
        <option value="auto">Automatic</option>
        <option value="ntp">Time servers (NTP) only</option><option value="ha">Home Assistant only</option></select>
      <div class="help">Automatic: Home Assistant's time once it adopted the Link, the time servers while it is away.</div></div></div>
    <div class="actions"><button>Save</button><span class="msg"></span></div>
  </form>
</section>

<section data-tab="network" class="net">
  <h2>Setup without a network</h2>
  <p class="note">How a Link with no network gets onto your Wi-Fi again. A Link that was set up before waits
  10 minutes first, and takes a new network only with a press of its action button.</p>
  <div class="grid"><div class="stat"><div class="k">Now</div><div class="v" id="improv-now">?</div></div></div>
  <form data-api="/api/settings">
    <div class="row"><label for="setup_ap">Setup Wi-Fi network</label>
      <div><select id="setup_ap" name="setup_ap"><option value="on">When there is no network</option>
        <option value="off">Never</option></select>
      <div class="help">An open network, "&lt;name&gt; Setup &lt;id&gt;", whose page a phone opens by itself.</div></div></div>
    <div class="row"><label for="improv">Setup over Bluetooth</label>
      <div><select id="improv" name="improv"><option value="on">When there is no network</option>
        <option value="off">Never (Bluetooth stays off)</option></select>
      <div class="help">Improv Wi-Fi, from the Home Assistant app (Add device).</div></div></div>
    <div class="actions"><button>Save</button><span class="msg"></span></div>
  </form>
  <p class="note after">With both off, a Link that loses its network needs an Ethernet cable (holding the action button
  10 s resets the network to automatic).</p>
</section>

<!-- System -->
<section data-tab="system">
  <h2>Password</h2>
  <p class="note" id="pw-state">This page has no password.</p>
  <form data-api="/api/settings" id="pw-form">
    <div class="row"><label for="web_password">New password</label>
      <div><input type="password" id="web_password" name="web_password" maxlength="64" autocomplete="new-password">
      <div class="help">Empty and saved: no password. Any user name. The connection itself is not encrypted.</div></div></div>
    <div class="actions"><button>Save</button><span class="msg"></span></div>
  </form>
</section>

<section data-tab="system" id="ssh-sec" class="hidden">
  <h2>SSH keys</h2>
  <p class="note">The keys that may log in to the Link over SSH, as root (there is no password login). They are the
  unit's own and kept with its settings: updates and a factory reset leave them. Adding or removing one waits for this
  page's password, or a press of the Link's button.</p>
  <div class="grid" id="ssh-list"></div>
  <span class="msg" id="ssh-list-msg"></span>
  <div class="row"><label for="ssh-new">Add a key</label>
    <div><textarea id="ssh-new" rows="3" placeholder="ssh-ed25519 AAAA… you@computer"></textarea>
    <div class="help">One public key: the line in your <code>~/.ssh/id_ed25519.pub</code> (or <code>id_rsa.pub</code>), as
    it is. Never the private key.</div></div></div>
  <div class="actions"><button type="button" id="ssh-add">Add</button><span class="msg" id="ssh-msg"></span></div>
</section>

<section data-tab="system" id="update-sec" class="hidden">
  <h2>Updates</h2>
  <p class="note">An update goes into the Link's other slot, and the Link reboots into it (the music stops for about
  20 s). It runs on trial: if it does not come up, the Link goes back to the version before by itself, which stays in
  the other slot until the next update.</p>
  <div class="grid">
    <div class="stat"><div class="k">This version</div><div class="v" id="upd-version">?</div></div>
    <div class="stat"><div class="k">Last change</div><div class="v" id="upd-last">-</div></div>
    <div class="stat"><div class="k">The other slot</div><div class="v" id="upd-other">-</div></div>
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
  <p class="note after">Checking asks GitHub for the latest release, only when you press it. A file: a release's
  <code>sendspin-link-system.tar</code> (the whole system), or a player binary you built (it goes in with the rest
  of this version); a file needs no signature.</p>
  <p class="note warn hidden" id="upd-source"></p>
  <form data-api="/api/settings" id="upd-form">
    <div class="row"><label for="update_verify">Release signatures</label>
      <div><select id="update_verify" name="update_verify"><option value="on">Checked: only a signed release installs</option>
        <option value="off">Not checked: any release, by its checksums alone</option></select>
      <div class="help">Checked: a release must be signed with the signing key (the project's, which signs each release
      offline, unless you set your own below). Without a page password, a change of anything here waits for a press
      of the Link's action button.</div></div></div>
    <details id="upd-adv"><summary>Advanced</summary>
      <div class="row"><label for="update_repo">Releases from</label>
        <div><input type="text" id="update_repo" name="update_repo" maxlength="100" placeholder="apnar/sendspin-link (the project's)" spellcheck="false">
        <div class="help">The GitHub repository (owner/name) whose latest release Check for an update offers: a
        fork's, for your own builds. Empty: the project's.</div></div></div>
      <div class="row"><label for="update_key">Signing key</label>
        <div><input type="text" id="update_key" name="update_key" maxlength="56" placeholder="RW… (empty: the project's keys)" spellcheck="false">
        <div class="help">A minisign public key (the line of its <code>.pub</code> file that starts with RW) in place
        of the project's release keys, for releases you sign yourself. Empty: the project's.</div></div></div>
    </details>
    <div class="actions"><button>Save</button><span class="msg"></span></div>
  </form>
</section>

<section data-tab="system">
  <h2>Backup</h2>
  <p class="note">The settings as a file. Not in it: the pairings and Home Assistant's key; restored onto another Link,
  the name, host name and address stay that Link's own.</p>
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
  <p class="note after">Passwords go in only while this page has a password itself.</p>
</section>

<section data-tab="system">
  <h2>Maintenance</h2>
  <div class="actions top0">
    <button class="plain" id="log-btn">Show the log</button>
    <button class="plain" id="diag-btn">Download diagnostics</button>
    <button class="plain" id="restart-btn">Restart the player</button>
    <button class="danger hw-linux" id="reboot-btn">Reboot the Link</button>
    <button class="danger hidden" id="factory-btn">Factory reset</button>
    <label class="hidden" id="factory-ssh-row"><input type="checkbox" id="factory-ssh"> with it, remove the SSH keys</label>
    <span class="msg" id="maint-msg"></span>
  </div>
  <pre id="log" class="hidden"></pre>
  <form data-api="/api/settings">
    <details><summary>Advanced</summary>
      <div class="row"><label for="syslog">Syslog server</label>
        <div><input type="text" id="syslog" name="syslog" maxlength="100" placeholder="none">
        <div class="help">Host or address (:port, 514 by default): the log also goes there over UDP. Empty: off.</div></div></div>
      <div class="actions"><button>Save</button><span class="msg"></span></div>
    </details>
  </form>
</section>

<section data-tab="system">
  <h2>Diagnostics</h2>
  <p class="note">The CPUs slow down by themselves when the chip gets hot.</p>
  <div class="grid" id="diag"></div>
</section>

</div>
</div>
</main>
<script>
"use strict";
const $ = (s, r = document) => r.querySelector(s);
const $$ = (s, r = document) => [...r.querySelectorAll(s)];
const SETUP_ADDR = "10.94.173.1";   // the setup Wi-Fi network's page (sl::net::SETUP_AP_ADDR; a test checks they agree)
const TABS = ["home", "sound", "inputs", "device", "network", "system"];
let caps = {}, ap = false;

async function post(url, data) {
  const r = await fetch(url, { method: "POST", headers: { "X-Sendspin-Link": "1",
    "Content-Type": "application/x-www-form-urlencoded" }, body: new URLSearchParams(data) });
  if (!r.ok) throw new Error(r.status + " " + (await r.text()));
  return r.json();
}
function msg(el, text, kind) { el.textContent = text; el.className = "msg " + (kind || ""); }
// innerHTML only when it changed: the status comes every 2 s, and rewriting it would take the focus off its buttons
function setHTML(el, h) { if (el._h !== h) { el.innerHTML = h; el._h = h; } }
const show = (el, on) => el.classList.toggle("hidden", !on);
// Without a page password the Link asks for a press of its action button before it hands itself over (an update, a
// factory reset, forgetting Home Assistant's key): wait for it, then the action's own answer.  r: the first answer
const sleep = ms => new Promise(res => setTimeout(res, ms));
async function viaButton(r, m) {
  if (r.job && !r.press) {   // (with a password: running already, its answer comes in the status)
    msg(m, "Working…", "warn");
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
  msg(m, `This page has no password: press the Link's action button (it blinks purple) within ${r.within} s to ${r.what} (while music plays, the first press pauses it, the second confirms).`, "warn");
  const end = Date.now() + (r.within + 5) * 1000;
  let pressed = false, lost = 0;
  for (;;) {
    await sleep(700);
    let d;
    try { d = await (await fetch("/api/status")).json(); lost = 0; }
    catch (e) { if (pressed && ++lost > 2) return { ok: true, restarting: true }; continue; }   // (restarting into it)
    if (d.press_done && d.press_done.id === r.id) return d.press_done.result;
    if (d.press_busy === r.id) { if (!pressed) msg(m, "Pressed; working…", "warn"); pressed = true; continue; }
    if (d.press && d.press.id === r.id) { if (Date.now() < end) continue; }
    return { ok: false, errors: "The button was not pressed in time (or another request came in): nothing was done." };
  }
}
function esc(s) { return String(s).replace(/[&<>"]/g, c => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;" })[c]); }

// Tabs: the hash names a tab, or an element whose tab then opens (and its <details>), scrolled to
const tabLink = t => $(`#tabs a[href="#${t}"]`);
function showTab(scroll) {
  const h = decodeURIComponent(location.hash.slice(1));
  let tab = TABS.includes(h) ? h : "", target = null;
  if (!tab && h) {
    target = document.getElementById(h);
    const s = target && target.closest("[data-tab]");
    if (s) tab = s.dataset.tab; else target = null;
  }
  if (!tab || tabLink(tab).classList.contains("hidden")) tab = "home";
  $$("[data-tab]").forEach(s => s.classList.toggle("tab-off", s.dataset.tab !== tab));
  $$("#tabs a").forEach(a => { if (a.hash === "#" + tab) a.setAttribute("aria-current", "page"); else a.removeAttribute("aria-current"); });
  if (target && scroll) {
    const d = target.closest("details");
    if (d) d.open = true;
    target.scrollIntoView({ block: "center" });
    if (target.focus) target.focus({ preventScroll: true });
  }
}
function syncTabs() {   // a tab whose sections are all hidden or absent here (no hardware, no network) loses its link
  let changed = false;
  for (const t of TABS) {
    const a = tabLink(t), on = $$(`[data-tab="${t}"]`).some(s => !s.classList.contains("hidden") && !s.classList.contains("nocap"));
    if (a.classList.contains("hidden") === on) { show(a, on); changed = true; }
  }
  if (changed) showTab(false);
}
window.addEventListener("hashchange", () => showTab(true));
document.addEventListener("click", ev => {   // (the same hash again fires no hashchange)
  const a = ev.target.closest('a[href^="#"]');
  if (a && a.hash === location.hash) showTab(true);
});

function syncShown() {
  $$("[data-show]").forEach(s => { const i = $("#" + s.dataset.show); if (i) s.textContent = i.value; });
  show($("#level-row"), $("#line_out").value === "fixed");
  // (a board that is the subwoofer has no sub out to turn off: its crossover always in sight)
  const subOn = (caps.absent || []).includes("sub_out") || $("#sub_out").value !== "off";
  $$(".sub-row").forEach(r => show(r, subOn));
  show($("#prio-row"), $("#input").value === "auto");
  const li = $("#line_in").value !== "off";   // (off: no capture at all, so the input's settings do nothing)
  $$(".li-row").forEach(r => show(r, li));
  show($("#gain-row"), li && ($("#input").value === "auto" || $("#input").value === "rca"));
  if (caps.hw) show($("#input-sec"), li);
  $$(".static-only").forEach(e => show(e, $("#mode").value === "static"));
  // (no Ethernet: Wi-Fi whatever an old setting or a Link's restored backup says)
  const wifi = caps.ethernet === false || $("#connection").value !== "ethernet";
  $$(".wifi-row").forEach(e => show(e, wifi));
  if (wifi) show($("#wifi-pw-row"), $("#wifi_open").value !== "on");
  const fixed = $("#startup_volume_mode").value === "fixed";
  show($("#startup_volume_n"), fixed);
  show($("#startup_volume_pct"), fixed);
  $("#startup_volume").value = fixed ? ($("#startup_volume_n").value || "30") : "last";
  $("#mdns-name").textContent = ($("#hostname").value || "?") + ".local";
}

// Unsaved changes: a dot on the form's tab, "Unsaved changes" beside its button ("Save and restart" when one of them
// restarts the player), and a warning on leaving the page.  Reloading the settings leaves such a form as it is
const saveBtn = f => $("button:not([type])", f);
function setDirty(f, on, el) {
  const b = saveBtn(f);
  if (!b) return;
  if (!b.dataset.label) b.dataset.label = b.textContent;
  if (on) {
    f.dataset.dirty = "1";
    if (el && el.hasAttribute("data-restart")) f.dataset.restart = "1";
    msg($(".msg", f), "Unsaved changes", "warn");
  } else { delete f.dataset.dirty; delete f.dataset.restart; }
  b.textContent = f.dataset.restart ? "Save and restart" : b.dataset.label;
  const s = f.closest("[data-tab]");
  if (s) tabLink(s.dataset.tab).classList.toggle("dirty", $$(`[data-tab="${s.dataset.tab}"] form[data-dirty]`).length > 0);
}
const kept = el => el.form && el.form.dataset.dirty;
window.addEventListener("beforeunload", ev => { if ($("form[data-dirty]")) { ev.preventDefault(); ev.returnValue = ""; } });

// A field marked data-live applies as soon as it changes (a slider on release): just its key, none that restarts
async function applyLive(el) {
  const m = $(".msg", el.form);
  msg(m, "Applying…");
  try {
    const r = await post(el.form.dataset.api, { [el.name]: el.value });
    msg(m, r.ok ? "Applied." : (r.errors || "Not applied"), r.ok ? "ok" : "err");
  } catch (e) { msg(m, "Not applied: " + e.message, "err"); }
}
function onEdit(ev) {
  syncShown();
  const el = ev.target, f = el.form;
  if (!f || !f.dataset.api) return;
  if (el.hasAttribute("data-live")) { if (ev.type === "change") applyLive(el); return; }
  setDirty(f, true, el);
}
document.addEventListener("input", onEdit);
document.addEventListener("change", onEdit);

// The setup Wi-Fi network: only "Set up Wi-Fi" (the Link refuses everything else there; hiding it is for the eye)
function enterAp() {
  ap = true;
  document.body.classList.add("ap");
  show($("#ap-sec"), true);
}

async function loadSettings() {
  const resp = await fetch("/api/settings");
  if (resp.status === 403) { enterAp(); return; }
  const d = await resp.json();
  caps = d.caps;
  $$(".hw").forEach(e => show(e, caps.hw));
  // what the board has no hardware for (caps.absent: setting keys): their rows, and a section or an Advanced left
  // without any, out of sight, whatever else would show them (nocap, beside hidden)
  $$(".nocap").forEach(e => e.classList.toggle("nocap", false));
  for (const k of caps.absent || []) { const el = $("#" + k); const r = el && el.closest(".row"); if (r) r.classList.add("nocap"); }
  // (no Ethernet port, an Echo Sub: Wi-Fi only, no choice of connection)
  if (caps.ethernet === false) $("#connection").closest(".row").classList.add("nocap");
  $$("section.hw, details").forEach(box => {
    const rows = [...box.querySelectorAll(".row")];
    if (rows.length && rows.every(r => r.classList.contains("nocap"))) box.classList.add("nocap");
  });
  $$(".net").forEach(e => show(e, caps.network));
  $$(".hw-linux").forEach(e => show(e, caps.network));
  for (const [k, v] of Object.entries(d.settings)) { const el = $("#" + k); if (el && el.name && !kept(el)) el.value = v; }
  const sv = d.settings.startup_volume;
  if (!kept($("#startup_volume"))) {
    $("#startup_volume_mode").value = sv === "last" ? "last" : "fixed";
    if (sv !== "last") $("#startup_volume_n").value = sv;
  }
  if (!kept($("#web_password"))) $("#web_password").value = "";
  $("#pw-state").textContent = d.settings.password_set ? "This page is protected by a password." : "This page has no password.";
  show($("#backup-secrets-l"), d.settings.password_set);
  show($("#nopw-banner"), !d.settings.password_set && !localStorage.getItem("nopw-hidden"));
  show($("#update-sec"), caps.update);
  show($("#ssh-sec"), caps.ssh);
  // where releases come from and how they are checked, always in sight when not the project's defaults
  {
    const st = d.settings, parts = [];
    if (st.update_repo) parts.push("Releases come from " + st.update_repo + ", not the project.");
    if (st.update_verify === "off") parts.push("Signatures are not checked: Install takes any release there, by its checksums alone.");
    else if (st.update_key) parts.push("Signatures are checked with your own key (…" + st.update_key.slice(-8) + "), not the project's.");
    const box = $("#upd-source");
    box.textContent = parts.join(" ");
    show(box, caps.update && parts.length > 0);
    if (st.update_repo || st.update_key) $("#upd-adv").open = true;
  }
  if (d.ssh_keys) {
    let h = "";
    for (const k of d.ssh_keys)
      h += stat(k.type === "other" ? "Written by hand" : k.type, esc(k.comment || "(no comment)") +
        (k.tail ? sub("…" + esc(k.tail)) : "") +
        ` <button type="button" class="danger ssh-remove" data-index="${k.index}" data-id="${esc(k.id)}" data-what="${esc(k.comment || k.type)}">Remove</button>`);
    setHTML($("#ssh-list"), h || stat("Keys", "none: SSH lets nobody in"));
  }
  show($("#factory-btn"), caps.factory_reset);
  show($("#factory-ssh-row"), caps.factory_reset && caps.ssh);
  show($("#pair-token-row"), d.pairing_token);
  $("#pair-token").value = d.pairing_token || "";
  if (caps.update && d.update) {
    $("#upd-version").textContent = caps.version + (d.update.slot ? " (slot " + d.update.slot.toUpperCase() + ")" : "") +
      (d.update.trial ? ", on trial" : "");
    $("#upd-other").textContent = d.update.other_state === "off" ? "not bootable" + (d.update.prev_version && d.update.prev_version !== "?" ? " (was " + d.update.prev_version + ")" : "") :
      (d.update.prev_version || "?") + (d.update.other_state === "trial" ? ", not yet proven" : "");
    $("#upd-last").textContent = d.update.last || "-";
    $("#upd-root").textContent = "level " + d.update.root + (d.update.root < d.update.root_needed ?
      " (this player needs " + d.update.root_needed + ": update the root)" : "");
    const back = $("#upd-back");
    show(back, d.update.prev);
    back.textContent = "Go back to " + (d.update.prev_version || "the previous version");
  }
  if (d.network && !$("#net-form").dataset.dirty) {
    for (const [k, v] of Object.entries(d.network)) { const el = $("#" + k); if (el && typeof v === "string") el.value = v; }
    $("#wifi_open").value = d.network.wifi_open ? "on" : "off";
    $("#wifi_password").value = "";
    $("#wifi_password").placeholder = !d.network.wifi_saved || d.network.wifi_open ? "" :
      d.network.wifi_wpa3 ? "saved: leave empty to keep it" : "saved for WPA2 only: enter it again for WPA3";
  }
  syncShown();
  syncTabs();
}

let btState = {};
function renderBt(b) {
  show($("#bt-sec"), b && caps.hw);
  show($("#bt-home"), b);
  if (!b) return;
  btState = b;
  const names = { off: "Off", ready: "Ready (no phone connected)", pairing: "Pairing open", connected: "Connected", playing: "Playing" };
  let now = esc(names[b.state] || b.state);
  if (b.device) now += ": " + esc(b.device);
  if (b.pairing_left) now += sub(`pairing open, ${b.pairing_left} s left`);
  setHTML($("#bt-now"), now);
  $("#bt-codec").textContent = b.codec || "none";
  $("#bt-pair").textContent = b.pairing_left ? "Stop pairing" : "Pair a phone";
  show($("#bt-pair"), b.on || b.pairing_left);
  show($("#bt-off"), !b.on && !b.pairing_left);
  let h = "";
  for (const p of b.paired)
    h += stat(p.name || "A phone", esc(p.addr) + ` <button type="button" class="danger bt-forget" data-addr="${esc(p.addr)}">Forget</button>`);
  setHTML($("#bt-paired"), h || stat("Paired", "none yet"));
}

function mhz(khz) { return Math.round(khz / 1000) + " MHz"; }
function volts(uv) { return (uv / 1e6).toFixed(2) + " V"; }
function sub(t) { return ` <span class="t-mute">${t}</span>`; }
function systemTiles(s, temp) {
  if (!s) return "";
  let h = stat("CPU speed", mhz(s.cpu_khz) + sub(`range ${mhz(s.cpu_min_khz)}–${mhz(s.cpu_max_khz)}, ${esc(s.governor)}`));
  if (s.vproc_uv > 0)
    h += stat("CPU voltage", volts(s.vproc_uv) + sub(`allowed ${volts(s.vproc_min_uv)}–${volts(s.vproc_max_uv)}`));
  if (temp !== undefined)
    h += stat("SoC temperature", temp.toFixed(1) + " °C" +
      sub((s.throttle_mc ? `slows down at ${s.throttle_mc / 1000} °C` : "") +
          (s.critical_mc ? `, switches off at ${s.critical_mc / 1000} °C` : "")));
  const capped = s.cap_khz > 0 && s.cap_khz < s.cpu_max_khz;
  if (s.cooling_state !== undefined || capped)
    h += stat("Thermal throttling", s.cooling_state > 0 || capped ?
      `<span class="dot off"></span>Active: limited to ${mhz(s.cap_khz)}` + (s.cooling_state > 0 ? sub(`step ${s.cooling_state} of ${s.cooling_max}`) : "") :
      `<span class="dot on"></span>None` + sub(`up to ${mhz(s.cpu_max_khz)} allowed`));
  if (s.load !== undefined) h += stat("Load", s.load.toFixed(2) + sub("average of the last minute, 4 cores"));
  return h;
}
function stat(k, v) { return `<div class="stat"><div class="k">${esc(k)}</div><div class="v">${v}</div></div>`; }
function dot(on, yes, no) { return `<span class="dot ${on ? "on" : "off"}"></span>${esc(on ? yes : no)}`; }
function dur(s) { const h = Math.floor(s / 3600), m = Math.floor(s % 3600 / 60); return h ? `${h} h ${m} min` : `${m} min`; }

let ctlState = {};
async function loadStatus() {
  let d;
  try { d = await (await fetch("/api/status")).json(); } catch (e) { setHTML($("#status"), stat("Status", "not reachable")); return; }
  $("#title").textContent = d.name;
  document.title = d.name + " · sendspin-link";
  $("#subtitle").textContent = `sendspin-link ${d.version} · ${d.hostname}${d.ip ? " · " + d.ip : ""}`;
  if (ap) return;
  // Home: what matters day to day
  let h = stat("Music Assistant", dot(d.connected, d.synced ? "Connected" : "Connected, syncing", "Not connected"));
  if (d.mdns_conflict) h += stat("Name conflict", `<span class="t-bad">${esc(d.mdns_conflict)}</span>` +
    sub("rename one of them (the name under Device, or the host name under Network)"));
  h += stat("Playing", d.playing ? esc(d.format) : "Idle");
  if (d.muted) h += stat("Volume", "Muted");
  ctlState = d;
  if (document.activeElement !== $("#ctl-vol")) { $("#ctl-vol").value = d.volume; $("#ctl-vol-n").textContent = d.volume; }
  $("#ctl-mute").textContent = d.muted ? "Unmute" : "Mute";
  if (caps.hw && caps.inputs) {
    h += stat("Input", esc(d.input) + (d.streaming ? " · streaming" : "") +
      (d.no_pcm ? ` <span class="t-warn">no PCM signal (nothing, or Dolby/DTS): muted</span>` : ""));
    h += stat("Input signal", dot(d.signal, "Present", "None") + sub(`${d.level.toFixed(0)} dBFS, peak ${d.peak.toFixed(0)} dBFS`) +
      (d.clipping ? ` <span class="t-bad">clipping: lower the <a href="#line_in_gain">RCA input gain</a> (or the source)</span>` : ""));
  }
  if (caps.hw && caps.headphones) h += stat("Headphones", d.headphones ? "Plugged in" : "Not plugged in");
  if (d.iface) h += stat("Connection", d.iface === "wlan0" ?
    "Wi-Fi · " + esc(d.wifi_ssid || "") + (d.wifi_security ? " · " + esc(d.wifi_security) : "") +
    (d.wifi_signal ? " · " + d.wifi_signal + " dBm" : "") : "Ethernet");
  setHTML($("#status"), h);
  // System: diagnostics
  let g = systemTiles(d.system, d.soc_temp);
  g += stat("Sync delay", d.delay_ms + " ms");
  if (caps.hw) {
    const glitches = (n, what) => n + " " + what + (n === 1 ? "" : "s");
    const a = glitches(d.underruns, "underrun") + (d.out_stalls ? ", " + glitches(d.out_stalls, "stall") : "");
    const c = glitches(d.overruns, "overrun") + (d.in_stalls ? ", " + glitches(d.in_stalls, "stall") : "");
    g += stat("Audio glitches", "Output: " + a + sub(`line-in: ${c}; since the player started`));
  }
  g += stat("Up", dur(d.uptime) + (d.last_restart ? sub("player started: " + esc(d.last_restart)) : ""));
  if (caps.kernel) g += stat("Kernel", esc(caps.kernel));
  if (d.ip6 && d.ip6.length) g += stat("IPv6", d.ip6.map(esc).join("<br>"));
  setHTML($("#diag"), g);
  renderBt(d.bluetooth);
  $("#level-now").textContent = d.level.toFixed(0);
  if (d.clock_text) {
    $("#clock-now").textContent = d.clock_text;
    $("#improv-now").textContent = d.improv ? d.improv[0].toUpperCase() + d.improv.slice(1) : "?";
    $("#clock-src").textContent = d.clock_source === "Home Assistant" && d.clock_set ?
      "Home Assistant (" + Math.max(0, Math.round((d.clock - d.clock_set) / 60)) + " min ago)" : (d.clock_source || "?");
  }
  const pr = d.pairing || {};
  setHTML($("#pair-state"), dot(pr.paired, "Yes", "No"));
  $("#pair-last").textContent = pr.last || "none";
  const pb = $("#pair-banner");
  show(pb, pr.window || pr.code);
  if (pr.window) setHTML(pb, "<b>A server asks to pair.</b> Press the Link's action button to allow it (only if you started it).");
  else if (pr.code) setHTML(pb, "<b>Pairing code: " + esc(pr.code) + "</b> &mdash; type it into Music Assistant.");
  show($("#ha-card"), d.ha_api);
  if (d.ha_api) {
    $("#ha-node").textContent = d.ha_node;
    setHTML($("#ha-key"), dot(d.ha_key, "Yes, key set", "Not yet"));
    $("#ha-clients").textContent = d.ha_clients;
  }
  const left = d.net_pending || 0;
  show($("#confirm-banner"), left > 0);
  $("#confirm-left").textContent = left;
  syncTabs();
}

$$("form[data-api]").forEach(f => f.addEventListener("submit", async ev => {
  ev.preventDefault();
  syncShown();
  const m = $(".msg", f), data = {};
  $$("[name]", f).forEach(e => { data[e.name] = e.value; });
  if (f.id === "net-form" && data.mode === "dhcp") { delete data.address; delete data.gateway; delete data.dns; }
  msg(m, "Saving…");
  try {
    let r = await post(f.dataset.api, data);
    if (r.press) r = await viaButton(r, m);   // (a first page password, or the update source, waits for the button)
    if (!r.ok) { $$("details", f).forEach(x => { x.open = true; }); msg(m, r.errors || "Not saved", "err"); return; }
    setDirty(f, false);
    if (f.id === "net-form") { netApplied(m, r); return; }
    if (r.restart) { msg(m, "Saved. The player restarts…", "warn"); waitBack(m); }
    else msg(m, "Saved.", "ok");
    if (f.id === "pw-form") loadSettings();
    // (the update source changed: its line on the card, and an Install offered for the old source goes)
    if (f.id === "upd-form") { $("#upd-install").classList.add("hidden"); msg($("#upd-msg"), ""); loadSettings(); }
  } catch (e) { msg(m, "Not saved: " + e.message, "err"); }
}));

function netApplied(m, r) {
  if (r.unchanged) { msg(m, "Nothing changed.", "ok"); return; }
  const url = r.url;
  m.innerHTML = `Applied. Open <a href="${esc(url)}">${esc(url)}</a> within ${r.confirm_within} s and press
    "Keep these settings", or the previous settings come back.` + (r.dhcp ? " With DHCP the address comes from your router; the mDNS name above works where your computer supports it." : "");
  m.className = "msg warn";
}

// After an update or "Go back": the Link reboots (about 20 s on Ethernet, longer on Wi-Fi), so wait for a status
// from a fresh boot (a small uptime), up to 3 minutes
async function waitReboot(m) {
  await sleep(5000);
  for (let i = 0; i < 175; i++) {
    try {
      const r = await fetch("/api/status");
      if (r.ok && (await r.json()).uptime < 300) {
        msg(m, "The Link is back after the reboot: the version is shown above (a new one runs on trial for a minute).", "ok");
        loadSettings(); return;
      }
    } catch (e) {}
    await sleep(1000);
  }
  msg(m, "The Link has not come back yet. Reload the page in a minute; if it stays away, it goes back to the previous version by itself.", "err");
}
async function waitBack(m) {
  await sleep(2500);
  for (let i = 0; i < 30; i++) {
    try { const r = await fetch("/api/status"); if (r.ok) { msg(m, "Saved; the player is back.", "ok"); loadSettings(); return; } } catch (e) {}
    await sleep(1000);
  }
  msg(m, "The player has not come back yet. Reload the page in a moment.", "err");
}

$("#nopw-hide").addEventListener("click", () => {
  localStorage.setItem("nopw-hidden", "1");
  show($("#nopw-banner"), false);
});
$("#confirm-btn").addEventListener("click", async () => {
  try { await post("/api/network/confirm", {}); show($("#confirm-banner"), false); loadSettings(); }
  catch (e) { msg($("#confirm-msg"), "Not confirmed: " + e.message, "err"); }
});
// The setup access point's join: a press of the button first (a set-up Link without a password), or a job at once;
// either way the answer comes in the status (press_done)
async function viaJob(r, m) {
  if (r.press) return viaButton(r, m);
  if (!r.job) return r;
  msg(m, "Joining (this can take up to two minutes)…", "warn");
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
    else msg(m, "Not joined: " + (r.errors || "?"), "err");
  } catch (e) { msg(m, "Not joined: " + e.message, "err"); }
});
// Scan for Wi-Fi networks; a click on one fills the form (pick)
async function scan(btn, box, pick) {
  btn.disabled = true; btn.textContent = "Scanning…";
  try {
    const d = await post("/api/wifi/scan", {});
    box.innerHTML = "";
    if (!d.networks || !d.networks.length) box.textContent = d.errors || "No networks found.";
    for (const n of d.networks || []) {
      const r = document.createElement("button");
      r.type = "button"; r.className = "plain pick";
      r.textContent = n.ssid + "   " + n.signal + " dBm" + (n.freq ? " · " + (n.freq >= 5000 ? "5" : "2.4") + " GHz" : "") +
                      (n.security ? " · " + (n.security === "open" ? "open" : n.security.toUpperCase()) : "");
      r.addEventListener("click", () => { box.classList.add("hidden"); pick(n); });
      box.appendChild(r);
    }
  } catch (e) { box.textContent = "Scan failed: " + e.message; }
  box.classList.remove("hidden");
  btn.disabled = false; btn.textContent = "Scan";
}
$("#ap-scan").addEventListener("click", () => scan($("#ap-scan"), $("#ap-list"), n => {
  $("#ap_ssid").value = n.ssid; $("#ap_password").focus();
}));
$("#wifi-scan").addEventListener("click", () => scan($("#wifi-scan"), $("#wifi-list"), n => {
  $("#wifi_ssid").value = n.ssid; $("#wifi_open").value = n.security === "open" ? "on" : "off";
  setDirty($("#net-form"), true); syncShown(); $("#wifi_password").focus();
}));
$("#wifi-test").addEventListener("click", async () => {
  const m = $("#wifi-test-msg");
  msg(m, "Testing… (up to a minute)");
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
async function sshChange(data, m) {
  try {
    const r = await viaButton(await post("/api/ssh-keys", data), m);
    msg(m, r.ok ? (data.action === "add" ? "Added: it can log in now" : "Removed") : (r.errors || "Not done"), r.ok ? "ok" : "err");
    if (r.ok && data.action === "add") $("#ssh-new").value = "";
    loadSettings();
  } catch (e) { msg(m, e.message, "err"); }
}
$("#ssh-add").addEventListener("click", () => {
  const key = $("#ssh-new").value.trim();
  if (!key) { msg($("#ssh-msg"), "Paste a public key first.", "err"); return; }
  if (/PRIVATE KEY/.test(key)) { msg($("#ssh-msg"), "That is a private key: paste the .pub file's line instead, and keep the private key to yourself.", "err"); return; }
  sshChange({ action: "add", key }, $("#ssh-msg"));
});
$("#ssh-list").addEventListener("click", (ev) => {
  const b = ev.target.closest(".ssh-remove");
  if (!b || !confirm("Remove the key " + b.dataset.what + "?\n\nIt can no longer log in over SSH.")) return;
  sshChange({ action: "remove", index: b.dataset.index, id: b.dataset.id }, $("#ssh-list-msg"));
});
$("#bt-paired").addEventListener("click", async (ev) => {
  const b = ev.target.closest(".bt-forget");
  if (!b || !confirm("Forget " + b.dataset.addr + "? It must be paired again to play here.")) return;
  const m = $("#bt-forget-msg");
  try {
    const r = await post("/api/bluetooth", { action: "forget", addr: b.dataset.addr });
    msg(m, r.ok ? "Forgotten (forget the Link on the phone too)" : (r.errors || "Not done"), r.ok ? "ok" : "err");
    setTimeout(loadStatus, 300);
  } catch (e) { msg(m, e.message, "err"); }
});
// A file from the Link (fetched with the page's header, so another site cannot have a browser fetch it), then saved
async function download(url, name) {
  const r = await fetch(url, { headers: { "X-Sendspin-Link": "1" } });
  if (!r.ok) throw new Error(r.status + " " + (await r.text()));
  const a = document.createElement("a");
  a.href = URL.createObjectURL(await r.blob());
  a.download = name;
  a.click();
  setTimeout(() => URL.revokeObjectURL(a.href), 10000);
}
$("#backup-btn").addEventListener("click", () =>
  download("/api/backup" + ($("#backup-secrets").checked ? "?secrets=1" : ""), "sendspin-link-backup.txt")
    .catch(e => msg($("#restore-msg"), "No backup: " + e.message, "err")));
$("#restore-btn").addEventListener("click", async () => {
  const m = $("#restore-msg"), f = $("#restore-file").files[0];
  if (!f) { msg(m, "Choose a backup file first.", "err"); return; }
  if (f.size > 5000) { msg(m, "That is not a backup (too large).", "err"); return; }
  if (!confirm("Restore " + f.name + "?\n\nIts settings replace the Link's current ones" +
               ($("#restore-net").checked ? ", the network's too (on trial)." : "."))) return;
  msg(m, "Restoring…");
  try {
    const r = await post("/api/restore", { backup: await f.text(), network: $("#restore-net").checked ? "on" : "off" });
    if (!r.ok) { msg(m, r.errors || "Not restored", "err"); return; }
    let t = "Restored." + (r.skipped ? " Left out (not in this version): " + r.skipped + "." : "") + (r.note ? " " + r.note : "") +
      (r.kept ? " The backup is from another Link, so this one kept its own " + r.kept + "." : "") +
      (r.password_skipped ? " The backup's page password was not taken: give the page a password under Password (the Link's button confirms it)." : "") +
      (r.update_skipped ? " Not taken without a page password: " + r.update_skipped + " (where updates come from and how they are checked): set them under Updates, where the Link's button confirms them." : "");
    if (r.network && !r.network.ok) t += " The network settings were not applied: " + (r.network.errors || "?");
    msg(m, t, r.network && !r.network.ok ? "warn" : "ok");
    $$("form[data-dirty]").forEach(x => setDirty(x, false));   // (the backup's values replace any unsaved ones)
    if (r.network && r.network.ok && !r.network.unchanged) netApplied($("#restore-msg"), r.network);
    if (r.restart) waitBack(m); else loadSettings();
  } catch (e) { msg(m, "Not restored: " + e.message, "err"); }
});

// Updates
let updLatest = "", updRepo = "";
$("#upd-check").addEventListener("click", async () => {
  const m = $("#upd-msg"), b = $("#upd-install");
  msg(m, "Asking GitHub…");
  b.classList.add("hidden");
  try {
    const r = await post("/api/update/check", {});
    if (!r.ok) { msg(m, r.errors || "Could not check", "err"); return; }
    updLatest = r.latest; updRepo = r.repo || "";
    const from = r.repo && r.repo !== "apnar/sendspin-link" ? " from " + r.repo : "";
    if (r.compare === "same") msg(m, "Up to date: " + r.latest + " is the latest release.", "ok");
    else if (r.compare === "ahead") msg(m, "This build is newer than the latest release (" + r.latest + ").", "ok");
    else if (r.compare === "older") msg(m, "The latest release, " + r.latest + ", is older than this version: nothing to install.", "ok");
    else if (r.verify && !r.signed) msg(m, r.latest + " is out but not signed yet: it can be installed once it is.", "warn");
    else {
      msg(m, "The latest release" + from + " is " + r.latest + (r.verify ? " (signed)." : " (signature checking off: not checked)."), "warn");
      b.textContent = "Install " + r.latest; b.classList.remove("hidden");
    }
  } catch (e) { msg(m, e.message, "err"); }
});
async function updAction(url, what, body, data) {
  const m = $("#upd-msg");
  msg(m, what + "… (then the Link reboots into it)");
  try {
    let r = body ? await (await fetch(url, { method: "POST", headers: { "X-Sendspin-Link": "1",
      "Content-Type": "application/octet-stream" }, body })).json() : await post(url, data || {});
    r = await viaButton(r, m);
    if (!r.ok) { msg(m, r.errors || "Not done", "err"); return; }
    msg(m, (r.version ? r.version + " is in place; the Link reboots into it" : "Rebooting") + "…", "warn");
    waitReboot(m);
  } catch (e) { msg(m, e.message, "err"); }
}
$("#upd-install").addEventListener("click", () => {
  if (confirm("Install " + updLatest + (updRepo ? " from " + updRepo : "") + "?\n\nIt goes into the other slot and the Link reboots into it (the music stops for about 20 s).")) updAction("/api/update/install", "Downloading " + updLatest, null, { tag: updLatest });
});
$("#upd-back").addEventListener("click", () => {
  if (confirm($("#upd-back").textContent + "?\n\nThe Link reboots into the other slot.")) updAction("/api/update/rollback", "Going back");
});
$("#upd-upload").addEventListener("click", () => {
  const f = $("#upd-file").files[0];
  if (!f) { msg($("#upd-msg"), "Choose a file first.", "err"); return; }
  if (confirm("Install " + f.name + "?\n\nIt is checked first; then it goes into the other slot and the Link reboots into it."))
    updAction("/api/update/upload", "Uploading " + f.name, f);
});

$("#diag-btn").addEventListener("click", () =>
  download("/api/diagnostics", "sendspin-link-diagnostics.txt").catch(e => msg($("#maint-msg"), "No diagnostics: " + e.message, "err")));
$("#log-btn").addEventListener("click", async () => {
  const p = $("#log"), b = $("#log-btn");
  if (!p.classList.contains("hidden")) { show(p, false); b.textContent = "Show the log"; return; }
  try { p.textContent = await (await fetch("/api/log")).text(); }
  catch (e) { msg($("#maint-msg"), "No log: " + e.message, "err"); return; }
  show(p, true); b.textContent = "Hide the log";
  p.scrollTop = p.scrollHeight;
});
$("#restart-btn").addEventListener("click", async () => {
  if (!confirm("Restart the player?\n\nThe music stops for a few seconds.")) return;
  const m = $("#maint-msg");
  try { await post("/api/restart", {}); msg(m, "Restarting…", "warn"); waitBack(m); } catch (e) { msg(m, e.message, "err"); }
});
$("#factory-btn").addEventListener("click", async () => {
  const ssh = $("#factory-ssh").checked;
  if (!confirm("Factory reset?\n\nEverything goes back to the defaults: all settings, this page's password, the " +
      "network (Ethernet with DHCP; the Wi-Fi forgotten) and the host name. Music Assistant sees a new player and " +
      "Home Assistant has to add the Link again. " +
      (ssh ? "The SSH keys go too: nobody can log in over SSH until a key is added again on this page (with a press " +
             "of the Link's button). The software and its log stay."
           : "The software, its log and the SSH keys stay (tick \"remove the SSH keys\" if the Link changes hands).") +
      "\n\nDownload a backup first if you may want the settings back.")) return;
  const m = $("#maint-msg");
  try {
    const r = await viaButton(await post("/api/factory-reset", { confirm: "erase", ssh: ssh ? "remove" : "keep" }), m);
    if (!r.ok) { msg(m, r.errors || "Not done", "err"); return; }
    if (r.restarting) { msg(m, "Resetting. The Link comes back on Ethernet with DHCP under its default name.", "warn"); return; }
    m.innerHTML = `Resetting. The Link comes back on Ethernet with DHCP as <a href="${esc(r.url)}">${esc(r.url)}</a>.`;
    m.className = "msg warn";
  } catch (e) { msg(m, e.message, "err"); }
});
$("#reboot-btn").addEventListener("click", async () => {
  if (!confirm("Reboot the Link?\n\nIt is back in about 20 s.")) return;
  const m = $("#maint-msg");
  try { await post("/api/reboot", {}); msg(m, "Rebooting.", "warn"); } catch (e) { msg(m, e.message, "err"); }
});

$$(".msg").forEach(e => e.setAttribute("role", "status"));
if (location.hostname === SETUP_ADDR) { enterAp(); loadStatus(); }   // (the settings may be refused there)
else { showTab(true); loadSettings().then(loadStatus); }
setInterval(loadStatus, 2000);
</script>
</body>
</html>
)HTML";
