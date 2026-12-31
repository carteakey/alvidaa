**Research and documentation:** [@PureBreadBagel](https://github.com/PureBreadBagel)  
**Research period:** November–December 2026  
**Evidence status:** Community reported.

# Alvidaa launcher research

## Background
After I had gotten the documented Hardware and successfully rooted my TV. I wanted a debloated launcher working on my TV. But I ran into quite a few issues considering the firmware version and outdated libraries.

## Compatibility with VIDAA U06.10

Following my successful acquisition of persistent root access, I began investigating the compatibility of Alvidaa with VIDAA U06.10.

During development, several differences and limitations were encountered within this model's operating environment. These required adaptations to the native launcher, process supervision and startup integration.

| Component | Compatibility result |
| --- | --- |
| Native ARMv7 binaries | Working |
| DirectFB rendering | Working |
| Persistent storage | Working |
| Stock launcher restoration | Working during testing |
| Automatic native launcher startup | Working |
| Returning to stock VIDAA | Working |
| Returning to Alvidaa | Working |
| Lane 1 web launcher | Untested |
| Lane 3 native Home integration | Untested |
| Lane 4 native launcher | Working experimentally |

A model-specific profile was introduced to accommodate the television's existing software environment and launcher behaviour.

### Compatibility issues with upstream Alvidaa

The original Alvidaa implementation required several adaptations before the native launcher could operate reliably on VIDAA U06.10.

#### Native application ABI

One of the most significant incompatibilities was discovered within the native application callback interface.

The callback layout used by VIDAA U06.10 differed from the layout expected by Alvidaa. In particular, the older interface lacked the `onDestroyEx` callback, resulting in a displacement of subsequent virtual function positions.

This initially allowed the native launcher to render its interface, but interacting with the launcher using the television's remote control caused a segmentation fault.

The callback layout was subsequently adapted for U06.10, allowing remote control navigation to function correctly.

#### Inter-process communication

The television uses the following native communication interfaces:

| Interface | Identifier |
| --- | --- |
| IPC message queue | `lmq` |
| Model RPC interface | `lomodelrpc` |
| Stock launcher process | `hisenseUI` |

Although native model getters successfully returned information during testing, observer callbacks and clock update notifications were not initially functioning.

A model-specific profile, identified as `toshiba-u6-experimental`, was introduced to accommodate the television's native communication interfaces and stock launcher behaviour.

#### Graphics and framebuffer availability

The television exposes multiple framebuffer devices, but their availability during native launcher startup was inconsistent.

During development, DirectFB encountered the following error when attempting to access `/dev/fb2`:

```text
errno=19 (ENODEV)
```

Additional failures occurred during vendor graphics memory-pool initialisation.

These issues demonstrated that the presence of framebuffer device nodes alone was insufficient to establish that the graphics environment was ready for native rendering.

Further adaptations to startup sequencing and process supervision were therefore required.

#### Stock launcher ownership and restoration

The native launcher also required adaptations to how ownership of the interface was transferred between Alvidaa and the original VIDAA launcher.

An in-place restoration strategy was introduced for this model, allowing the original launcher to be restored without permanently replacing its executable.

Early persistent startup attempts were deliberately refused when successful stock launcher restoration could not be verified.

Following further development, automatic startup, restoration of the original VIDAA launcher and returning to Alvidaa were successfully demonstrated.

### Compatibility summary

| Compatibility issue | Result |
| --- | --- |
| Native application callback ABI mismatch | Resolved experimentally |
| Remote control segmentation fault | Resolved experimentally |
| Native IPC and model RPC compatibility | Adapted for U06.10 |
| Observer callback functionality | Not fully verified |
| DirectFB initialisation failures | Startup adapted |
| Stock launcher ownership | Adapted |
| Stock launcher restoration | Successfully demonstrated |
| Persistent native launcher startup | Successfully demonstrated |

These adaptations were developed and tested within an experimental downstream implementation of Alvidaa and have not yet been integrated into upstream.

**Evidence status:** Community reported.

## Native Lane 4 launcher

Rather than pursuing the web-based launcher approach, I focused my development on Alvidaa's native Lane 4 implementation.

This approach allows Alvidaa to render its own interface directly on the television using native graphics libraries, rather than relying on the VIDAA browser environment.

### Native launcher architecture

The experimental U06.10 implementation consists of several cooperating components:

| Component | Responsibility |
| --- | --- |
| `alvidaa-ui` | Native interface rendering and user interaction |
| `alvidaa-supervisor` | Process supervision, launcher ownership and recovery |
| Model-specific profile | Configuration for the U06.10 operating environment |
| DirectFB | Native display and framebuffer integration |
| OpenGL ES | Hardware-accelerated graphics rendering |
| `lmq` | Native inter-process communication |
| `lomodelrpc` | Communication with the television's native model interface |

The implementation runs within the existing VIDAA Linux environment and makes use of the television's original graphics libraries and system services.

No replacement kernel or operating system was required.

### Initial rendering tests

During the initial native rendering tests, Alvidaa successfully displayed its interface on the television.

| Test | Observed result |
| --- | --- |
| Hidden rendering preview | Passed |
| Visible rendering preview | Passed |
| Time to first rendered frame | Approximately 244 ms during preview testing |
| GPU acceleration | Reported active |
| Missing font glyphs | 0 |
| Remote control navigation | 4/4 navigation tests passed |

These initial results demonstrated that the television was capable of running the native Alvidaa interface.

However, successful rendering alone did not establish that Alvidaa could safely replace the stock VIDAA launcher during normal operation.

### Native input and system integration

Following adaptations to the native callback interface, remote control navigation was successfully demonstrated.

Native model getters also successfully retrieved information from the television's existing system services.

However, certain observer callbacks and automatic update notifications remained problematic during testing. Consequently, complete compatibility with the native model interface has not yet been established.

### Launcher ownership

One of the more challenging aspects of this implementation was establishing reliable ownership of the television's interface.

The existing VIDAA application manager, `app_man`, is responsible for launching the stock `hisenseUI` process. This introduced potential conflicts when Alvidaa attempted to assume control of the interface.

### Current status

The experimental native Lane 4 implementation has successfully demonstrated:

- Native interface rendering.
- Hardware-accelerated graphics.
- Remote control navigation.
- Communication with existing VIDAA system services.
- Persistent launcher startup.
- Returning to the original VIDAA launcher.
- Returning from VIDAA to Alvidaa.

Although these results demonstrate the feasibility of a native Alvidaa launcher on VIDAA U06.10, the implementation remains experimental and has not undergone extensive compatibility or long-term stability testing.

**Evidence status:** Community reported.

## Persistent boot integration
I had originally wanted persistent ALVIDAA because the Stock VIDAA launcher is very much bloated with streaming services that I personally won't ever use. 
So I wanted to achieve an on-boot Alvidaa launcher, where Alvidaa would automatically launch once the required VIDAA system services and graphics interfaces were ready.

# Problems with development...

I had about 43 bugs during the development of Coldboot Alvidaa

The most notable ones are

- Graphics availability. Framebuffer init fails during startup.
- Startup timing took 90s in total. System services were not always ready even then.
- Launcher Ownership. Conflicts with the stock VIDAA launchers `app_man`
- Stock Restoration had made persistent startup complicated. Peristent startup refused when restoration couldnt be verified.
- Runtime Directory Collisions. Existing temporary directories had prevented other start up attempts.
# Persistent Startup Architecture
The implementation was subsequently adapted to use a supervised startup process, making use of writable persistent storage and the existing boot integration.

The supervisor was responsible for coordinating launcher startup, monitoring the replacement interface and retaining the ability to restore the original VIDAA launcher.

Several safeguards were introduced:

- Verification of the installed Alvidaa components.

- Prevention of conflicting launcher instances.

- Readiness checks before transferring launcher ownership.

- Verification of stock launcher restoration.

- Unique temporary runtime directories to prevent collisions.

- Automatic fallback when startup fails.

- A model-specific stock launcher interlock was also introduced to coordinate ownership of the television's interface.

## Process supervision and automatic fallback
If ALVIDAA launcher ever failed for any reason, I wanted to make sure that the TV remained usable despite a launcher error and so it would return to the original VIDAA launcher just in case.

Rather than permanently replacing the original VIDAA launcher, the experimental implementation uses a separate supervisor to manage launcher ownership, monitor the replacement process and coordinate restoration of the original interface.

# The custom Supervisor
I adapted the `alvidaa-supervisor` to make certain features possible than from the original implementation. Since some of the features it requires is not on U6.

- Process Monitoring. Detects a crash with the launcher.
- Instances managment. Prevents two or more launchers running at the same time.
- Startup Validation, checks to see if the launcher can start at all.
- Launcher ownership that transitions between ALVIDAA and VIDAA launchers.
- Restores Stock VIDAA following a launcher crash.
- Startup Control, I can disable cold boot ALVIDAA start up at any time I want.

## Testing and results

Throughout the development of the experimental Alvidaa implementation, I conducted various tests to establish compatibility, functionality and recovery behaviour on VIDAA U06.10.

All results were obtained on my Toshiba/Vestel VS1165UD1_0400 television running firmware V0000.06.10S.N1222.

### Native launcher testing

| Test | Result |
| --- | --- |
| Native ARMv7 executable compatibility | Passed |
| DirectFB initialisation | Passed following adaptations |
| Native interface rendering | Passed |
| GPU-accelerated rendering | Reported working |
| Font rendering | Passed |
| Remote control navigation | Passed following ABI adaptations |
| Native model getters | Passed during testing |
| Native observer callbacks | Partially tested |
| Native model interface compatibility | Incomplete |

### Persistent startup and recovery testing

| Test | Result |
| --- | --- |
| Persistent root access following cold boot | Passed |
| Automatic Alvidaa startup | Passed |
| Native interface rendering following cold boot | Passed |
| Stock launcher interlock | Successfully demonstrated |
| Returning to stock VIDAA | Passed |
| Returning from VIDAA to Alvidaa | Passed |
| Automatic fallback following broker failure | Passed |
| Stock launcher restoration verification | Passed during recorded recovery |
| Refusal to start when restoration was unverified | Passed |
| Alvidaa component checksum verification | Passed |

### Failures encountered

Several failures were encountered throughout development, particularly during the earlier stages of the native launcher port.

| Failure | Outcome |
| --- | --- |
| Native callback ABI incompatibility | Adapted for U06.10 |
| Remote control navigation segmentation fault | Resolved during testing |
| Framebuffer initialisation errors | Startup adapted |
| Native communication broker failure | Stock VIDAA recovered |
| Stock launcher ownership conflicts | Interlock introduced |
| Temporary runtime directory collisions | Unique directory creation introduced |
| Persistent startup refusal | Subsequently achieved successful startup |

Although these failures considerably complicated development, they also provided useful information regarding the differences between VIDAA U06.10 and the environments originally targeted by Alvidaa.

### Outstanding testing

The following areas require further investigation before this implementation can be considered stable:

| Test | Status |
| --- | --- |
| Extended continuous operation | Not fully tested |
| Long-term memory and resource consumption | Not fully tested |
| Repeated cold boot reliability | Limited testing |
| Standby and resume reliability | Not fully verified |
| Recovery from unexpected power loss | Untested |
| Comprehensive stock application compatibility | Incomplete |
| Recovery from system-level failures | Untested |
| Compatibility with other U06.10 models | Untested |
| Lane 1 web launcher | Untested |
| Lane 3 native Home integration | Untested |

### Overall result

The experimental implementation successfully demonstrated that Alvidaa's native Lane 4 launcher could operate on this VIDAA U06.10 model, including persistent startup and transitions between Alvidaa and the original VIDAA interface.

However, these results were obtained on a single television using an experimental downstream implementation. They do not establish compatibility with every VIDAA U06.10 device or indicate that the implementation is ready for general distribution.

**Evidence status:** Community reported.

## Teardown and recovery

Throughout development, I wanted to ensure that the experimental Alvidaa launcher could be disabled without permanently affecting the original VIDAA installation.

The implementation allows persistent Alvidaa startup to be disabled and the original VIDAA launcher to be restored. Returning to stock VIDAA and subsequently returning to Alvidaa were both successfully tested.

The original firmware partitions were not directly modified during launcher development.

Although launcher restoration has been successfully demonstrated, complete removal of all experimental components and full firmware recovery have not been comprehensively tested.

## What this finding includes and leaves out

### Includes

- Compatibility findings for VIDAA U06.10.
- Native application ABI differences.
- Native Lane 4 rendering and remote control compatibility.
- Model-specific adaptations.
- Persistent boot integration.
- Process supervision and automatic fallback.
- Successful tests, development failures and outstanding limitations.

### Leaves out

- Installation instructions for the experimental implementation.
- Proprietary vendor binaries and firmware images.
- Detailed boot modification procedures.
- Unrelated experimental features.
- Claims of compatibility with other VIDAA models.

The findings presented here are community-reported results from an experimental downstream implementation and do not represent official upstream support.

Made with love and the Purest of Bagels!
