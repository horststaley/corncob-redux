# Corncob Redux on iPhone and iPad

The whole game, menus, campaigns, missions, COBWORKS and sound included, on
iPhone and iPad, flown by tilting the device. It is built from the same
sources as the PC and Mac games, with a platform layer of its own in
[src/](src) in place of their window, keyboard and OpenGL: a full-screen
landscape view drawn with Metal, the device's motion, touch buttons, a
hardware keyboard and game controllers. The PC and Mac builds don't use
anything here.

It needs iOS 17 or later, on any iPhone or iPad that runs it.

## Playing

### Flying by tilt

Hold the device in landscape, tilted back towards you as you would hold it to
read. That is the stick's centre when a flight starts, and **LEVEL**, top left,
makes however you hold it then the centre. From there:

- turn the screen like a steering wheel to roll: clockwise rolls right;
- tilt the top edge away from you to push the nose down, and towards you to
  pull it up.

The first 2 degrees do nothing, so the aircraft stays steady in your hands;
full deflection comes 30 degrees beyond them, at 32. The stick goes through the original's
joystick response, as a PC joystick does.

On foot, the same tilt turns you, clockwise to the right, and looks up and down,
towards you to look up; **THR +** and **THR -** walk forward and back. A
controller's left stick does the same.

**TILT**, at the top right of the menus, steps the sensitivity through ×0.5,
×0.75, ×1, ×1.5 and ×2 (full deflection at 62, 42, 32, 22 and 17 degrees), then
off; off, the device's motion is ignored, for flying with a controller or a
keyboard. The setting is kept.

### Buttons

In flight:

| Button | Where | Does |
| --- | --- | --- |
| THR + / THR - | left | throttle up and down while held |
| BRK | left, bottom | wheel brakes while held |
| FIRE | right, large | guns while held |
| MSL | beside FIRE | missile |
| VIEW | top right | the cockpit or the chase camera |
| MENU | top right | the game's menu, which pauses |
| LEVEL | top left | recentres the tilt |

In the menus, the arrows move as the arrow keys do, **OK** is Enter and
**BACK** is Escape. Where the game asks for a name, **ABC** brings up the
on-screen keyboard.

A hardware keyboard works as on the PC, every key binding included. A game
controller flies with its left stick, the right stick's sideways movement as
the rudder, the triggers as the throttle, A to fire the guns, B for a missile,
X for the brakes, Y to change the view and Menu for the menu; in the menus, the
D-pad and A and B.

### Renderers

The game starts on the CPU renderer, the original's look. **Renderer: GPU** in
the modern looks' options draws the 3D views with Metal and turns on every
modern look not chosen otherwise, as on the Mac and PC. Saves and settings stay
in the app's own storage. The Files app shows its Documents folder, where the
developer options below write frame times and stills.

Leaving the app, for the home screen or a call, pauses the flight in the menu,
as the PC game does when its window loses focus.

## Installing from Xcode

You need a Mac with Xcode 16 or later, CMake 3.30 or later
(`brew install cmake`), and an Apple ID; a free one will do. With a free Apple
ID the app stays installed for 7 days, after which you install it again the
same way; a paid developer account makes that a year.

1. In Xcode, open **Settings**, then **Accounts**, and add your Apple ID.
   Choose its team, **Your Name (Personal Team)**, then **Manage
   Certificates**, and add an **Apple Development** certificate with **+**.
   The team's ID, ten letters and digits, is that certificate's
   **Organisational Unit** in Keychain Access, where it is named
   **Apple Development: your Apple ID**.
2. Generate the Xcode project, with your team and a bundle identifier of your
   own: free accounts can't use `com.corncobredux.game`, which may be taken.

   ```sh
   cmake -S . -B build-ios -G Xcode -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_ARCHITECTURES=arm64 \
     -DCORNCOB_IOS_TEAM=YOURTEAMID -DCORNCOB_IOS_BUNDLE_ID=com.yourname.corncob
   open build-ios/corncob.xcodeproj
   ```

3. Connect the iPhone or iPad with a cable and unlock it. On the device, turn
   on **Developer Mode** in **Settings**, **Privacy & Security**, if iOS asks
   for it, which it does after the first attempt to install.
4. In Xcode's toolbar choose the **corncob_ios** scheme and your device, then
   **Product**, **Run**. The first build takes several minutes.
5. The first time, iOS refuses to open an app from a developer it doesn't
   know: in **Settings**, **General**, **VPN & Device Management**, choose your
   Apple ID and trust it.

To play without Xcode attached, stop it in Xcode and start Corncob from the
home screen. Choose the **Release** configuration in the scheme's **Run**
settings (**Product**, **Scheme**, **Edit Scheme**) for full speed: Debug is
several times slower.

### In the simulator

The same project builds for the iOS Simulator: choose a simulator instead of
the device. The simulator has no motion sensor, so fly it with a keyboard or
controller, or with the made-up tilt below. Without a team, `-DCORNCOB_IOS_TEAM`
left out, the app is built unsigned, which the simulator runs as it is.

### From CI

The [iOS workflow](../../.github/workflows/ios.yml) builds the app for the
simulator and for devices, unsigned, on every change, and keeps both for 7 days
as `corncob-redux-ios-simulator` and `corncob-redux-ios-device-unsigned`. The
simulator build installs with `xcrun simctl install booted Corncob.app`; the
device build has to be signed before a device will install it.

## TestFlight

On `master`, and when the workflow is started by hand, the iOS workflow's
TestFlight job archives the app, signs it with automatic signing and uploads it
to TestFlight for internal testers only. It is skipped until a developer
account's details are added to the repository as Actions secrets
(**Settings**, **Secrets and variables**, **Actions**):

| Secret | What it is |
| --- | --- |
| `APPLE_TEAM_ID` | the developer team's ID, from the account's Membership details |
| `APP_STORE_CONNECT_KEY_ID` | an App Store Connect API key's ID |
| `APP_STORE_CONNECT_ISSUER_ID` | the issuer ID shown above the keys |
| `APP_STORE_CONNECT_API_KEY` | the key's `.p8` file, its whole text |

The key is made in App Store Connect under **Users and Access**,
**Integrations**, **App Store Connect API**, with the Admin role, which
automatic signing needs to make the distribution certificate and profile. The
app must exist in App Store Connect first, with the same bundle identifier: the
job uses `com.corncobredux.game` unless the repository variable
`IOS_BUNDLE_ID` names another. Each upload's build number is the workflow run's
number. Nothing is released to the App Store.

## For developers

### Launch options

The app takes options, from `xcrun simctl launch` or the arguments in Xcode's
scheme, for tests and stills; each is `--name` or `--name=value`.

| Option | Does |
| --- | --- |
| `--theatre=NAME` | starts in free flight there, as the PC game's `--theatre` does |
| `--skip-intro` | starts at the main menu |
| `--renderer=cpu` or `gpu` | the renderer, set in the settings as the PC game's `--renderer` does, so kept if the settings are saved during the run |
| `--resolution=WxH` | the 3D view's resolution, rather than the screen's |
| `--scene=NAME` | flies a scripted scene, such as `white-sands-landing` |
| `--hold-at=SECONDS` | stops the `--scene` that far into its flight, still drawn, as the capture tool's `--advance` does |
| `--capture=FILE.png` | saves the frame shown at `--capture-at` seconds, or once a scene holds after that, then ends unless `--seconds` is given |
| `--frame-times=FILE` | logs each flight frame's time, as the PC game's option does |
| `--seconds=N` | ends the app after N seconds |
| `--simulate-tilt=ROLL,BACK` or `wave` | a made-up tilt: the screen turned ROLL degrees and tilted BACK from upright, or rolling and pitching to and fro; free flight then starts in an aircraft 300 metres up rather than on foot, and it prints what the tilt does to the aircraft once a second |
| `--throttle-up=SECONDS` | holds the throttle open from the start |
| `--press=KEY@SECONDS,…` | presses keys at set times, 0 seconds or more: `enter`, `escape`, `space`, the arrows or a letter |
| `--no-sound`, `--no-music` | silence |
| `--no-controls` | hides the buttons |
| `--save-dir=PATH` | keeps saves and settings there |

Files are in the app's Documents folder. [simulator-run.sh](simulator-run.sh)
is what CI runs in the simulator: free flight in White Sands with each
renderer, flown by the made-up tilt, and stills of the White Sands landing.

### How it is built

The top-level CMakeLists.txt builds the app when `CMAKE_SYSTEM_NAME` is `iOS`,
with Apple's Clang, and leaves out GLFW, OpenGL and Boost, which the app
doesn't use. The game's libraries are built as for the PC; the Metal renderer,
[src/metal](../../src/metal), takes the place of the OpenGL renderer, drawing
the same geometry with the same shaders in Metal's language, and finishing the
frame on the GPU as the OpenGL renderer does. The tilt's mapping, in plain C
in [src/tilt.c](src/tilt.c), is checked on every platform by the `ios_tilt`
test, which also flies the game's aircraft by it.

On a Mac, `-DCORNCOB_METAL=ON` with Apple's Clang builds the Metal renderer
into the capture tool too, as CI's `metal-looks` job does to hold it to the
CPU renderer and set it beside the OpenGL renderer.

Left out: the App Store, Apple Watch and Apple TV.
