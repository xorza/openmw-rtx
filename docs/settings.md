# Settings

The `[RTX]` settings, the upstream settings the fork changes, and those the ray tracer declines. Every other setting is
upstream's, as [OpenMW's manual](https://openmw.readthedocs.io/en/latest/reference/modding/settings/index.html)
describes it.

## `[RTX]`

The ray tracer is the one renderer the game starts. It needs a GPU with hardware ray tracing, NVIDIA Turing or AMD RDNA
2 or later; on any other the game does not start, and its error box says what is missing.

`upscaler` is read at startup. The others take effect at once.

### distant land cells

Float, 0 to 30, default 10.

How far out from the eye the world is built, in cells. The fog closes at the same distance. Zero follows `viewing
distance` in the camera section, which barely leaves the loaded cells at its default.

`object paging` and `object paging min size` in the terrain section decide whether distant statics stand and how small
they may be; both are read at startup.

### upscaler

One of `off`, `fsr`, `dlss`, default `fsr`.

- `off` traces at the frame's own size, with the renderer's denoisers and no anti-aliasing.
- `fsr` is AMD FSR 3.1, on any card.
- `dlss` is NVIDIA DLSS Ray Reconstruction, which denoises and upscales in one pass. It needs an NVIDIA RTX card, a
  driver that accepts it, and NVIDIA's feature library; where it cannot start, the game does not start and names the
  reason.

A name the setting does not know is read as `fsr`, and the log says so.

The feature library, `nvngx_dlssd.dll` on Windows and `libnvidia-ngx-dlssd.so.*` on Linux, is not part of OpenMW. The
launcher's **Download DLSS** button fetches it from NVIDIA's release, with the licence linked beside it, into
`%LOCALAPPDATA%/openmw/dlss` or `$XDG_DATA_HOME/openmw/dlss`; a copy beside the game's executable is found first. Super
Resolution's library (`nvngx_dlss.dll`, `libnvidia-ngx-dlss.so.*`) is not used. The launcher and the settings window
offer DLSS only where the card is NVIDIA's and the library is installed.

### upscale

One of `ultraperformance`, `performance`, `balanced`, `quality`, `native`, default `balanced`.

How far below `[Video] resolution` the frame is traced: a third of each side, a half, 1/1.7, 1/1.5, or its full size.
`native` upscales nothing and serves as the anti-aliasing. It says nothing under `upscaler = off`. A name the setting
does not know is refused.

### hdr

Boolean, default true.

Whether the picture is shown in HDR10 where the window's display takes it. Lamps, fire, the sun and highlights rise over
white up to the display's own peak; the interface and everything under white stand as in SDR. It needs HDR switched on
in the system: Windows' display settings, or a Wayland desktop's. X11 has none. The checkbox under Options > Video is
greyed out where the display the window stands on shows no HDR, and the setting waits for one that does. Brightness is
the system's own SDR brightness control. Screenshots are SDR. On Windows, start the game again after moving its window
to another display or changing that brightness: until then it shows the picture for the old one.

### indirect lighting

Boolean, default true.

Whether light that reaches a surface off another surface is traced. Off, flat ambient light stands in for it, which
saves the most on a slow GPU, and a glossy surface reflects only its lamps.

### bounce rays

Integer, 1 to 4, default 1.

How many rays of indirect light each pixel traces a frame. The noise falls as one over the square root of the count, and
each ray costs about what the first one does. It says nothing with `indirect lighting` off.

## Upstream settings the fork changes

- **`[Video] resolution x`, `resolution y`** (default 0): the resolution the game renders at, world and interface
  together, whatever the window's size. The picture is scaled to fit, with black bars where the aspect differs. 0 in
  either is the window's own resolution. Upstream kept the window's size here; a file that states it so is moved to
  `window width` and `window height` on the first start.
- **`[Video] window width`, `window height`**: the size in Windowed mode, in the desktop's unit: points on Wayland,
  pixels on Windows and X11.
- **`[Video] window mode`**: 0 is exclusive fullscreen at the desktop's mode, 1 a borderless window over the display, 2
  a window.
- **`[Video] gamma`** (default 1): corrects the world's picture on every platform, screenshots included, and leaves the
  interface, videos and maps alone. Upstream's `contrast` is gone.
- **`[General] crash hang seconds`** (0 to 86400, default 20): seconds without a frame after which the crash catcher
  writes a report and asks whether to end the game. The watch begins at the first frame. Zero turns it off.
- **`[GUI] scaling factor`, `font size`**: apply while the game runs, and are offered in game under Options > Video.
- **`[Navigator] enable nav mesh disk cache`**: keeps navmesh tiles across sessions in the `navmesh` folder of the
  user's cache directory, shared by every profile, and builds the whole world's on the loading screen. After a mod
  changed something only the places it touched are built again. Off, every tile is built as it is needed. Upstream's
  `write to navmeshdb` and `max navmeshdb file size` are gone.

## What the ray tracer declines

Only the OpenGL renderer reads these, and the game never starts it: the settings window and the launcher do not offer
them, and a value in `settings.cfg` changes nothing.

| section | keys | why |
|---|---|---|
| `[Camera]` | `near clip`, `small feature culling`, `small feature culling pixel size` | a ray starts at the eye, and nothing is culled by its size |
| `[Cells]` | `target framerate` | cells load off the frame |
| `[Fog]` | all | the air is integrated along each ray |
| `[General]` | `texture mag filter`, `texture min filter`, `texture mipmap` | every texture is filtered trilinearly |
| `[Groundcover]` | `stomp intensity`, `stomp mode` | plants stand still |
| `[Post Processing]` | all | the ray tracer has its own exposure, bloom and tone curve |
| `[Shaders]` | `adjust coverage for alpha test`, `antialias alpha test` | an alpha-tested surface is cut for each ray |
| `[Shaders]` | `auto use object normal maps`, `auto use object specular maps` | every model's maps are read |
| `[Shaders]` | `clamp lighting`, `classic falloff`, `clustered lighting`, `force per pixel lighting`, `light fade start`, `light radius multiplier`, `max lights`, `maximum light distance`, `particle point lighting` | every lamp in reach lights a surface, by its own falloff |
| `[Shaders]` | `match sunlight to sun` | the sun stands where its disc is |
| `[Shaders]` | `minimum interior brightness` | a room is lit by the ambient its record states |
| `[Shaders]` | `soft particles` | a particle is a volume a wall cuts softly |
| `[Shaders]` | `weather particle occlusion small feature culling pixel size` | nothing is culled by its size |
| `[Shadows]` | all | every surface casts a traced shadow |
| `[Stereo]`, `[Stereo View]` | all | the ray tracer draws one eye |
| `[Terrain]` | `composite map level`, `composite map resolution`, `debug chunks`, `distant terrain`, `lod factor`, `max composite geometry size`, `vertex lod mod`, `water culling` | each cell of the reach stands whole |
| `[Terrain]` | `object paging active grid`, `object paging merge factor`, `object paging min size cost multiplier`, `object paging min size merge factor` | each distant object is placed whole |
| `[Video]` | `antialiasing` | the reconstruction resolves the edges |
| `[Water]` | all | water reflects and refracts by its own rays |

The console and Lua answer a wireframe (`tww`, `debug.toggleRenderMode`) and a shader reload
(`debug.triggerShaderReload`, `debug.setShaderHotReloadEnabled`) with "not available under this renderer" and the
reason.
