# Opening the Echo Link

The install needs the Link's micro-USB, which is inside the case, on the edge of the main board. Opening the Link
takes a few minutes, **Torx T8 and T10** drivers, a thin knife and a few thin shims (plastic picks or guitar
picks); nothing is soldered. Close it again once Linux runs: updates
come over the network, and the cable is needed again only to recover from an install that went wrong.

The photos are of one of the two Links this project was brought up on; the serial numbers on its labels are
blurred. In them the knob is on the **front** and the jacks are on the **back**.

## 1. Unplug it and turn it over

Unplug everything, the power included, and lay the Link upside down. The four rubber feet are stuck on
with adhesive.

<img src="images/disassembly/01-bottom.jpg" width="600" alt="The Link upside down: four rubber feet, the label in the middle, the knob at the top, the jacks at the bottom">

## 2. Take off the two back feet

Lift the two feet nearest the jacks gently with a thin knife; their adhesive sticks again when they go back. Under
each is a T8 Torx screw. The two front feet hide no screws: leave them on. (Under the front-left one, in the photo,
are a few test pads, likely for a factory pogo-pin dock: a way to the board without opening the case, not yet
tried.)

<img src="images/disassembly/02-feet-off.jpg" width="600" alt="Three feet off: a Torx screw under each of the two back feet, test pads under the front-left one">

## 3. Undo the two screws

Undo both T8 screws and put them somewhere safe.

<img src="images/disassembly/03-screws-out.jpg" width="600" alt="The two screws out of the back feet's recesses">

## 4. Pull off the knob

Turn the Link the right way up. The knob pulls straight off its splined shaft, but it is a tight fit: work it off
slowly and evenly with several thin shims slid under it from different sides, rather than prying on one side.

<img src="images/disassembly/04-knob.jpg" width="600" alt="The knob on the front of the Link">
<img src="images/disassembly/05-knob-off.jpg" width="600" alt="The knob off: a plastic hub round the splined shaft, held by two Torx screws">

## 5. Take off the knob's hub

Undo the two T10 Torx screws that hold the plastic hub round the shaft, then lift the hub off. These screws hold the
insides to the front of the case.

<img src="images/disassembly/06-hub-screws-out.jpg" width="600" alt="The hub with its two screws out">
<img src="images/disassembly/07-hub-off.jpg" width="600" alt="The hub off, beside its two screws; the volume encoder's shaft in the opening">

## 6. Slide the insides out

The whole inside (the back panel with the jacks, the frame, the boards, and the front board with the knob's encoder
and the ring of LEDs) slides out of the case towards the back. Two small bumps on the inside of the case's top, left
and right near its back edge, sit in the back panel: lift that edge of the case slightly there with a shim, and push
the knob's shaft from the front to help it start.

<img src="images/disassembly/08-slide-out.jpg" width="600" alt="The inside sliding out of the case, the back panel first">
<img src="images/disassembly/09-open.jpg" width="600" alt="The inside out of the case, seen from the back: the back panel with its jacks and the action button">

## 7. The micro-USB

The micro-USB is on the main board's left edge (seen from the front), near the front, beside a small white
connector. Plug the data
cable in there. The Link runs out of its case as it is: plug its own power into the barrel jack on the back panel
too, since the micro-USB carries no power.

<img src="images/disassembly/10-micro-usb.jpg" width="600" alt="Side view of the inside: the micro-USB port on the main board's edge, near the front">

## Putting it back

The same in reverse; it slides back together smoothly. Slide the inside into the case until the back panel sits
on the two bumps, then the hub and its two T10 screws, the knob pressed onto its splines, the two T8 screws under
the back, and the two feet.

## The boards, for reference

<img src="images/disassembly/11-open-top.jpg" width="600" alt="The inside from above: the frame over the main board, the Wi-Fi antenna wire along it">
<img src="images/disassembly/12-main-board.jpg" width="600" alt="The underside of the main board: the Cirrus Logic codec and the converters">
<img src="images/disassembly/13-front-board.jpg" width="600" alt="The front board: the volume encoder, the ten LEDs of the ring and the headphone jack">

What each chip is: [hardware.md](hardware.md).
