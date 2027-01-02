# vk.blood

Vulkan bindings, a `vk.xml` bindings generator, and a page-based GPU memory
allocator for the Blood programming language. Generated directly from the
official Khronos Vulkan XML registry, covering **Vulkan 1.0 through 1.4** plus
8 core extensions.

- **No link-time Vulkan SDK dependency**: opens the system loader at runtime (`dlopen`) and dispatches through Blood `@indirect` function tables, similar to `volk`.
- **Effect-driven service & zero-GPU simulator**: code targets `service vk.Vk`, runnable on a real driver via `vk.Vk.Live` or on the pure in-memory `vk.Vk.Sim` + `vk.VkSimTape` layer for unit tests, fault injection, and property testing.
- **Linear handles & typestate command buffers**: `Instance`, `Device`, `Buffer`, `Image`, `DeviceMemory`, `Fence`, `Semaphore`, `CommandPool`, `Surface`, `SwapchainHandle`, `ImageView`, `RenderPass`, `Framebuffer`, `ShaderModule`, `PipelineLayout`, and `Pipeline` are `linear` handles; command buffers progress through `CommandBuffer` -> `RecordingCommandBuffer` -> `ExecutableCommandBuffer`.
- **WSI, graphics pipelines & presentation helpers**: surface adoption and capability queries, swapchains, render passes, framebuffers, shader modules, graphics pipelines, samplers, descriptor sets, image barriers, buffer-to-image staging copies, dynamic viewport/scissor/push constants, draw/submit/present commands, plus `vk.select_physical_device_for_surface`, `vk.Swapchain`, `vk.FrameSync`, `vk.CommandRing`, and `vk.Texture`.
- **Typed errors & struct defaults**: Vulkan error codes map to typed `fails { vk.Error }`; generated `@repr(C)` structs auto-populate `s_type` and zero-initialize optional fields.
- **GPU memory allocator**: page-based `MemoryAllocator` and `BufferManager` with first-fit coalescing free lists, staging uploads, persistent mapping, image allocations, buffer device address (BDA) support, and deferred `free_later` / `sync` / `trim`.
- **Typed GPU byte packing (`vk.GpuBytes`)**: explicit little-endian serialization for scalars, fixed arrays, tuples, and custom vertex/push-constant structs, backing `alloc.new_buffer_from`, `upload_buffer_from`, `push_buffer_from`, `upload_from_stage_of`, and `vk.cmd_push_constants_of`.

## Contents

- [Quick start](#quick-start)
- [Adding it to your project](#adding-it-to-your-project)
- [Basic usage](#basic-usage)
- [WSI, graphics pipelines & helpers](#wsi-graphics-pipelines--helpers)
- [Rotating 3D cube (`vk-cube`)](#rotating-3d-cube-vk-cube)
- [Textured 3D cube (`vk-textured-cube`)](#textured-3d-cube-vk-textured-cube)
- [Memory allocator](#memory-allocator)
- [How commands are loaded](#how-commands-are-loaded)
- [Project structure](#project-structure)
- [Regenerating the bindings](#regenerating-the-bindings)
- [License](#license)

---

## Quick start

```bash
git clone https://github.com/tonis2/vk.blood.git
cd vk.blood
blood test --show-output
blood run vk_demo.main
```

`blood test --show-output` runs the generator tests, `vk.Vk.Sim` simulator and
allocator unit/property tests, and live GPU tests against your installed Vulkan
driver.

The demo (`vk-demo`) enumerates Vulkan devices, runs a live buffer copy round
trip, and verifies a device-local staged upload through `MemoryAllocator` and
`BufferManager`.

---

## Adding it to your project

Add `vk` from GitHub pointing at the `vk` workspace member:

```bash
blood pkg add github:tonis2/vk.blood --branch main --path vk --allow-ffi
```

Or in your `package.blood`:

```blood
Package {
    name: "my_app"
    entry: "my_app.main"
    ffi: Ffi {}
    deps: [
        Dep {
            name: "vk"
            source: .Git {
                url: "https://github.com/tonis2/vk.blood.git"
                branch: "main"
                path: "vk"
            }
            allow_ffi: true
        }
    ]
}
```

> **Note:** Binary packages that `provide { std.Unsafe, vk.VkShim, vk.raw.VkIndirect, vk.Vk.Live(...) }` must declare both `allow_ffi: true` on the `vk` dependency and `ffi: Ffi {}` in their own `package.blood` (see `vk-demo/package.blood`).

---

## Basic usage

### Live driver vs simulator

Application code depends only on `needs { vk.Vk } fails { vk.Error }`. Swap the
provided layer to run against a real GPU or the in-memory simulator:

```blood
// Real GPU via runtime dlopen
provide { std.Unsafe, vk.VkShim, vk.raw.VkIndirect, vk.Vk.Live(vk.default_loader_paths()) } {
    run_app()?
}

// Pure in-memory simulator (no GPU or Vulkan loader required)
provide { vk.Vk.Sim } {
    run_app()?
}
```

### Creating an instance, device, and buffer copy

```blood
let ver = vk.Vk.instance_version()?
let inst = vk.Vk.create_instance(vk.InstanceDesc {
    app: vk.ApplicationDesc { name: "My App" }
})?
defer vk.Vk.destroy_instance(move inst)

let selected = vk.select_physical_device(inst)?
let pdev = selected.0

let qfs = vk.Vk.queue_family_properties(inst, pdev)?
let q_family = vk.find_queue_family(qfs, vk.raw.QUEUE_TRANSFER_BIT)?
let mp = vk.Vk.memory_properties(inst, pdev)?

let dev = vk.Vk.create_device(inst, pdev, vk.DeviceDesc {
    queues: [vk.QueueRequest { family_index: q_family, priorities: [1.0] }]
})?
defer vk.Vk.destroy_device(move dev)

let queue = vk.Vk.get_device_queue(dev, q_family, 0u32)?
let host_flags = vk.raw.MEMORY_PROPERTY_HOST_VISIBLE_BIT
    .with(vk.raw.MEMORY_PROPERTY_HOST_COHERENT_BIT)

let src_pair = vk.create_buffer_with_memory(
    dev,
    mp,
    vk.BufferDesc { size: 256u64, usage: vk.raw.BUFFER_USAGE_TRANSFER_SRC_BIT },
    host_flags,
)?
let src_buf = src_pair.0
let src_mem = src_pair.1
defer vk.Vk.destroy_buffer(dev, move src_buf)
defer vk.Vk.free_memory(dev, move src_mem)
```

For a complete runnable example including command pool, fence, and command
buffer typestate transitions, see [vk-demo/src/main.blood](vk-demo/src/main.blood).

---

## WSI, graphics pipelines & helpers

`vk.Vk` covers the full presentation and graphics rendering path on both
`vk.Vk.Live` and `vk.Vk.Sim`:

- **Surfaces & device selection**: `get_instance_proc_addr`, `adopt_surface`, `destroy_surface`, `surface_support`, `surface_capabilities`, `surface_formats`, `surface_present_modes`, and `vk.select_physical_device_for_surface`.
- **Swapchains & image views**: `create_swapchain`, `destroy_swapchain`, `swapchain_images`, `acquire_next_image`, `queue_present`, `create_swapchain_image_view`, `destroy_image_view`.
- **Render passes & framebuffers**: `create_render_pass`, `destroy_render_pass`, `create_framebuffer`, `destroy_framebuffer`.
- **Shaders & graphics pipelines**: `create_shader_module`, `destroy_shader_module`, `create_pipeline_layout`, `destroy_pipeline_layout`, `create_graphics_pipeline`, `destroy_pipeline`.
- **Samplers, descriptors & image transfers**: `create_sampler`, `destroy_sampler`, `create_descriptor_set_layout`, `destroy_descriptor_set_layout`, `create_descriptor_pool`, `destroy_descriptor_pool`, `allocate_descriptor_set`, `update_descriptor_set_image`, `cmd_bind_descriptor_sets`, `cmd_image_barrier`, `cmd_copy_buffer_to_image`.
- **Recording & presentation**: `cmd_begin_render_pass`, `cmd_end_render_pass`, `cmd_bind_graphics_pipeline`, `cmd_set_viewport`, `cmd_set_scissor`, `cmd_push_constants`, `cmd_bind_vertex_buffer`, `cmd_bind_index_buffer`, `cmd_draw`, `cmd_draw_indexed`, `queue_submit_sync`, `queue_present`.

`vk/src/helpers.blood` layers owning helpers on top:

- **`vk.Swapchain`** — manages a `SwapchainHandle`, `SurfaceFormat`, `Extent2D`, swapchain images, `ImageView`s, and optional `Framebuffer`s, with `create`, in-place `build_framebuffers` and `recreate`, and `destroy`.
- **`vk.FrameSync`** — manages per-frame fences/acquire semaphores and per-image present semaphores, with `frame_index`, `create`, `acquire`, `submit_and_present`, and `destroy` (deferring fence reset until `submit_and_present` so out-of-date swapchains never deadlock).
- **`vk.CommandRing`** — owns a resettable `CommandPool` and per-frame reusable command-buffer slots, with `create`, `begin_slot`, `abort_slot`, `end_slot`, scoped `record`, and `destroy`.
- **`vk.Texture`** — owns a device-local `ImageAlloc`, `ImageView`, and `Sampler`, uploaded from tightly packed RGBA8 bytes via `MemoryAllocator.stage_upload_image` (`Texture.from_rgba`, `image`, `image_view`, `sampler`, `destroy`).
- **`vk.wait_idle_quiet`** — best-effort `device_wait_idle` helper intended for `defer` teardown.

---

## Rotating 3D cube (`vk-cube`)

`vk-cube` renders an interactive rotating colored 3D cube using:

- `vk` (workspace dependency) for Vulkan rendering, `Swapchain`, `FrameSync`, `CommandRing`, and `MemoryAllocator`
- `shady` from [`https://github.com/tonis2/shady.blood`](https://github.com/tonis2/shady.blood) to compile `vk-cube/shaders/cube.shady` to SPIR-V at runtime
- `win` from [`https://github.com/tonis2/window.blood`](https://github.com/tonis2/window.blood) via `.Git` for cross-platform windowing and `VkSurfaceKHR` creation
- Blood's first-party `math` package for `OrbitCamera` view/projection transforms

Run interactively (left-drag to orbit, scroll to zoom, Esc or close button to exit):

```bash
blood run vk_cube.main
```

Run a bounded smoke test presenting 10 frames and exiting (optional `--shader PATH` overrides `cube.shady`):

```bash
blood run vk_cube.main -- --frames 10
```

> **Note:** On Linux systems where `clang` is invoked through a symlink outside `/usr` (for example, Linuxbrew on Fedora Silverblue/Atomic where `/home` links to `/var/home`), pass `BLOOD_CC="$(realpath "$(which clang)")"` when building external C FFI dependencies:
>
> ```bash
> BLOOD_CC="$(realpath "$(which clang)")" blood run vk_cube.main
> ```

---

## Textured 3D cube (`vk-textured-cube`)

`vk-textured-cube` renders an interactive lit, textured 3D cube using:

- `vk` (`Texture.from_rgba`, descriptor set layout/pool/set, image barriers, and `cmd_copy_buffer_to_image`)
- `shady` to compile `vk-textured-cube/shaders/textured_cube.shady` (combined `Sampler2D` + push constants + directional lighting) at runtime
- Blood's first-party `image` package to decode `vk-textured-cube/assets/texture.png` into RGBA8 bytes
- `win` and `math` for windowing and `OrbitCamera` transforms

Run interactively (optional `--texture PATH` and `--shader PATH` override the default assets):

```bash
blood run vk_textured_cube.main
```

Run a bounded smoke test presenting 10 frames and exiting:

```bash
blood run vk_textured_cube.main -- --frames 10
```

---

## Memory allocator

`vk/src/allocator.blood` and `vk/src/buffer_manager.blood` port the page-based
allocator from [Vulkan.c3](https://github.com/tonis2/Vulkan.c3):

```blood
let alloc = vk.MemoryAllocator.open(dev, vk.MemoryAllocatorConfig {
    mem_props: mp
    transfer_queue: queue
    transfer_queue_family: q_family
    default_page_size: 1_048_576u64
    frames_in_flight: 2u32
})?
defer vk.MemoryAllocator.destroy(dev, move alloc)

let dev_usage = vk.raw.BUFFER_USAGE_STORAGE_BUFFER_BIT
    .with(vk.raw.BUFFER_USAGE_TRANSFER_SRC_BIT)
    .with(vk.raw.BUFFER_USAGE_TRANSFER_DST_BIT)
let gpu_pool = alloc.new_buffer(dev, dev_usage, vk.raw.MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 4096u64, .None)?

let bm = vk.BufferManager.new()
let p0 = bm.add_gpu(move gpu_pool)
let r0 = bm.alloc(mut alloc, dev, p0, 64u64, 1u64, .Some(payload))?
let r1 = bm.alloc(mut alloc, dev, p0, 64u64, 256u64, .None)?
bm.push_bytes(mut alloc, dev, mut r1, tag)?

// Free safely after in-flight frames complete
vk.BufferManager.free_later(mut alloc, move bm)
```

Key types:
- `MemoryAllocator` — manages `MemoryPage` pools, `BufferAlloc`, `ImageAlloc`, staging uploads, `free_buffer_later` / `free_image_later`, `sync`, `trim`, and `stats`.
- `BufferManager` — sub-allocates aligned `Region`s inside GPU (`BufferAlloc`) or CPU-mirrored (`LocalBuffer`) pools.

---

## How commands are loaded

No Vulkan library is linked at build time. `vk.Vk.Live` resolves commands in
three stages through `vk/c/vk_shim.c` (`dlopen` / `dlsym` / `dlclose`) and
Blood `@indirect` function tables:

1. **`GlobalTable`** — loaded via `vkGetInstanceProcAddr(NULL, ...)` before creating an instance.
2. **`InstanceTable`** — loaded via `vkGetInstanceProcAddr(instance, ...)` when creating an instance.
3. **`DeviceTable`** — loaded via `vkGetDeviceProcAddr(device, ...)` when creating a device.

---

## Project structure

```
workspace.blood          Blood workspace definition (vk, vk-gen, vk-demo, vk-cube, vk-textured-cube)
package.lock             Pinned dependency lockfile (xml, math, image, shady, win)
update-bindings.sh       Fetches latest Khronos vk.xml and regenerates vk/src/gen/
vk/
  package.blood          Library manifest (name: "vk", version: "0.1.0", FFI shim config)
  c/vk_shim.c            Minimal dlopen/dlsym/dlclose, pointer address, and memcpy shim
  src/
    gen/                 Generated raw bindings (namespace vk.raw) — do not hand-edit
      enums.blood        Constants, enums, bitmasks, VkError
      types.blood        Raw handles, @repr(C) structs with defaults, union layouts
      commands.blood     @indirect commands and GlobalTable / InstanceTable / DeviceTable
    error.blood          Typed vk.Error and check_vk_result
    handles.blood        Linear handles and typestate command buffers
    desc.blood           Pointer-free descriptors and decoded query structs
    service.blood        service vk.Vk, service vk.VkSimTape, and selection/buffer helpers
    live.blood           vk.Vk.Live runtime loader layer
    sim.blood            vk.Vk.Sim pure in-memory simulator and fault-injection layer
    helpers.blood        select_physical_device_for_surface, Swapchain, FrameSync, CommandRing, Texture, wait_idle_quiet
    allocator.blood      MemoryAllocator, MemoryPage, BufferAlloc, ImageAlloc, and typed `*_from`/`*_of` helpers
    bytes.blood          GpuBytes trait, to_gpu_bytes / to_gpu_bytes_slice, and cmd_push_constants_of
    bytes_tests.blood    GpuBytes and typed allocator/push-constant tests
    buffer_manager.blood BufferManager, LocalBuffer, Region
    vk_tests.blood       Simulator, fault-injection, property, and live GPU tests
    graphics_tests.blood Swapchain, FrameSync, fault-injection, and live pipeline tests
    allocator_tests.blood Allocator unit, property, and live GPU tests
vk-gen/
  package.blood          Generator manifest (vk_gen, depends on xml)
  src/
    main.blood           CLI entry point
    xml_dom.blood        Flat arena XML DOM built on xml.Scanner
    model.blood          Parsed Vulkan registry IR
    parse_vk.blood       Khronos vk.xml parser
    emit_blood.blood     Deterministic Blood code emitter
    parser_tests.blood   Generator unit tests (including MemFs determinism test)
vk-demo/
  package.blood          Demo manifest (vk_demo)
  src/main.blood         Live Vulkan demo exercising copy + MemoryAllocator + BufferManager
vk-cube/
  package.blood          Cube example manifest (vk_cube, depends on vk, math, shady, win)
  shaders/
    cube.shady           Shady vertex + fragment shader compiled at runtime
  src/
    camera.blood         OrbitCamera using math.Mat4 and PushConstants (GpuBytes)
    shaders.blood        Runtime shady shader loader/compiler
    shaders_tests.blood  Shader compilation test
    main.blood           Interactive rotating 3D Vulkan cube (--frames N, --shader PATH)
vk-textured-cube/
  package.blood          Textured cube manifest (vk_textured_cube, depends on vk, math, image, shady, win)
  assets/
    texture.png          256x256 RGBA8 geometric emblem texture
  shaders/
    textured_cube.shady  Shady shader with Sampler2D, push constants, and diffuse lighting
  src/
    camera.blood         OrbitCamera and 128-byte MVP + model PushConstants (GpuBytes)
    assets.blood         Runtime shady shader compiler and image PNG decoder
    assets_tests.blood   Shader, PNG decode, and Vk.Sim textured pipeline tests
    main.blood           Interactive textured 3D Vulkan cube (--frames N, --shader PATH, --texture PATH)
```

---

## Regenerating the bindings

To download the latest `vk.xml` from Khronos (saved under ignored `assets/`)
and regenerate `vk/src/gen/*.blood`:

```bash
./update-bindings.sh
```

You can also run the generator directly against a local `vk.xml`:

```bash
blood run vk_gen.main -- /path/to/vk.xml [--out DIR] [--all-extensions] [--strict]
```

If no path argument is passed, `vk-gen` checks `$VULKAN_SDK/share/vulkan/registry/vk.xml`
and falls back to `assets/vk.xml`.

Do not hand-edit files under `vk/src/gen/`; update `vk-gen/src/` and regenerate.

---

## License

MIT — see [LICENSE](LICENSE).
