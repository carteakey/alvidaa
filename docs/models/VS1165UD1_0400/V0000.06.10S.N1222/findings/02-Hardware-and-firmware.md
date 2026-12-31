**Research and documentation:** [@PureBreadBagel](https://github.com/PureBreadBagel)  
**Research period:** November–December 2026  
**Evidence status:** Community reported.

## Background
Since I had fully achieved root access to this model of TV, I was extremely curious of how powerful the TV actually was and what it could possibly run.

Since I have modded all my consoles and love to know how powerful they are really; I wanted this to be as in depth as possible.

This involved investigating the CPU architecture, available instruction extensions, RAM size, internal storage size, if it contains additional hardware like HRNGs...Etc.

Knowing the hardware of a system would allow homebrew to be developed for it!


## Hardware specifications

I had inspected to see what hardware the OS could see and access, mainly from `/proc/cpuinfo`, `/proc/meminfo` and `/sys`.

The following specifications were identified during my research:

| Component | Specification |
| --- | --- |
| Manufacturer | Toshiba/Vestel |
| Internal model | VS1165UD1_0400 |
| SoC | MediaTek MTK9602 |
| Hardware platform | M7332 |
| Hardware revision | 0020 |
| CPU | ARM Cortex-A53 |
| CPU cores | 4 |
| CPU revision | r0p4 |
| CPU architecture | ARMv8-A |
| Running architecture | 32-bit ARMv7 |
| CPU clock frequency | Unknown |
| GPU | ARM Mali-G52 |
| GPU cores | 1 |
| GPU revision | r1p0 |
| GPU product ID | 0x7402 |
| GPU clock frequency | Unknown |
| Usable RAM | 1,207,804 KiB (~1.15 GiB) |
| Compressed swap (zram) | 603,132 KiB (~589 MiB) |
| Storage manufacturer | Samsung |
| Storage product identifier | 4FTE4R |
| Storage capacity | 4 GB (~3.64 GiB accessible main eMMC area) |
| Storage manufacturing date | January 2024 |
| Framebuffer driver | MStar |
| Reported framebuffer resolution | 1920 × 1080 |
| Device tree timer frequency | 12 MHz |
| Operating system | VIDAA U06.10 |
| Firmware | V0000.06.10S.N1222 |
| Linux kernel | 4.19.79+ |
| Stock C library | glibc 2.21 |
| Browser | Chromium 88 |
| SELinux | Permissive |

One particularly interesting discovery was that the television contains a 64-bit-capable Cortex-A53 processor but it was running a 32-bit ARM environment...Which is odd.


## CPU architecture and instruction extensions


| Extension | Function |
| --- | --- |
| half | Halfword load and store instructions |
| thumb | Compact ARM instruction encoding |
| fastmult | Fast integer multiplication |
| vfp | Hardware floating-point operations |
| edsp | Digital signal processing instructions |
| neon | SIMD acceleration for multimedia and mathematical operations |
| vfpv3 | Version 3 floating-point extensions |
| vfpv4 | Version 4 floating-point extensions |
| vfpd32 | 32 double-precision floating-point registers |
| tls | Thread-local storage support |
| idiva | Hardware integer division in ARM mode |
| idivt | Hardware integer division in Thumb mode |
| lpae | Large Physical Address Extension |
| aes | Hardware-accelerated AES encryption |
| pmull | Polynomial multiplication instructions |
| sha1 | Hardware-accelerated SHA-1 operations |
| sha2 | Hardware-accelerated SHA-256 operations |
| crc32 | Hardware-accelerated CRC32 calculations |

## Memory and storage

To investigate the television's memory capacity, I inspected `/proc/meminfo` and `/proc/swaps`. These interfaces provided information regarding usable RAM, memory allocation and swap configuration.

### Memory

| Property | Observed value |
| --- | --- |
| Total usable RAM | 1,207,804 KiB (~1.15 GiB) |
| Available memory during testing | 779,876 KiB (~762 MiB) |
| High memory | 761,856 KiB |
| Low memory | 445,948 KiB |
| Contiguous Memory Allocator (CMA) | 88 MiB |
| Swap capacity | 603,132 KiB (~589 MiB) |
| Active swap device | `/dev/zram0` |
| Swap usage during testing | 0 KiB |

Interestingly, the television uses zram for its swap storage. 
The physical amount of RAM installed remains unknown since the total installed memory could be different than the reported memory, and I wasn't able to open the back of my TV to find out.

### Storage

Further investigation of `/sys/block/mmcblk0/` revealed that the television uses Samsung eMMC storage.

| Property | Observed value |
| --- | --- |
| Manufacturer | Samsung |
| Product identifier | 4FTE4R |
| Manufacturer ID | 0x15 |
| OEM ID | 0x0100 |
| Manufacturing date | January 2024 |
| Logical sector size | 512 bytes |
| Total sector count | 7,634,944 |
| Accessible storage capacity | 3,909,091,328 bytes (~3.64 GiB) |
| Nominal storage capacity | 4 GB |

The main eMMC device contains 42 numbered partition entries, alongside additional boot partitions and device-mapper devices.

During my earlier rooting research, I created and verified backups of the main eMMC storage and both boot partitions. Further information regarding these backups is documented separately in my recovery research.

## Firmware and filesystem layout

Further investigation into the television's firmware revealed that VIDAA operates on a heavily customised Linux environment, running kernel version 4.19.79+ alongside glibc 2.21.
is a big ol' linux box.

By inspecting `/proc/mounts` and `/proc/partitions`, I was able to identify several important characteristics of the operating system's filesystem layout.

### Filesystem structure

| Path | Description |
| --- | --- |
| `/` | Read-only SquashFS root filesystem |
| `/var/local` | Writable persistent storage |
| `/usr/local` | Vendor software, libraries and startup scripts |
| `/opt` | Read-only ext4 filesystem containing application components |
| `/APPS` | Application-related files and data |
| `/proc` | Kernel and process information |
| `/sys` | Kernel device and hardware interfaces |
| `/dev/shm` | Temporary memory-backed storage |
| `/sys/kernel/debug` | Kernel debugging interfaces |

It has some read only directories, meaning I can not write to them even with root access. But. Writable persistent storage became particularly important throughout my research, as it allowed additional software and configuration files to be installed without directly modifying the original firmware partitions.

### Device-mapper and partition layout

The television uses several Linux device-mapper devices alongside its physical eMMC partitions.

| Device | Identified mount point |
| --- | --- |
| `/dev/root` | `/` |
| `/dev/dm-5` | `/usr/local` |
| `/dev/dm-6` | `/opt` |

Although 42 numbered partition entries were identified i am unsure what all of them do and future research is needed.

### Firmware extraction

Using the previously created eMMC backup, I successfully extracted the television's SquashFS root filesystem

| Property | Value |
| --- | --- |
| Starting sector | 206081 |
| Sector count | 73728 |
| Sector size | 512 bytes |
| Extracted image size | 37,748,736 bytes (36 MiB) |
| SHA-256 verification | Passed |

Two independently extracted copies produced matching SHA-256 checksums.

This allowed further firmware research to be conducted offline without requiring additional modifications to the television itself.

## Graphics and display


The exact GPU identification was obtained from `/sys/devices/platform/mali.0/gpuinfo`

```
Mali-G52 1 cores r1p0 0x7402
```

### GPU specifications

| Property | Observed value |
| --- | --- |
| GPU | ARM Mali-G52 |
| Architecture | Bifrost |
| Reported core count | 1 |
| Revision | r1p0 |
| Product ID | 0x7402 |
| Operating frequency | Unknown |
| Device nodes | `/dev/mali`, `/dev/mali0` |
| DRM device directory | `/dev/dri` not present |


### Framebuffer architecture

The television exposes four framebuffer device nodes, ranging from `/dev/fb0` to `/dev/fb3`.

By inspecting `/sys/class/graphics/`, I obtained the following information about the first two framebuffers:

| Property | fb0 | fb1 |
| --- | --- | --- |
| Driver identification | MStar FB0 | MStar FB1 |
| Reported display mode | 1920 × 1080 | 1920 × 1080 |
| Virtual resolution | 1920 × 2160 | 1920 × 3240 |
| Bits per pixel | 32 | 32 |
| Stride | 7680 bytes | 7680 bytes |
| Calculated virtual buffer size | 15.82 MiB | 23.73 MiB |

Interestingly, the virtual height of `fb0` is twice the reported display height, whilst `fb1` has three times the reported display height. This is consistent with double and triple buffering respectively, although the exact buffering implementation has not been confirmed.

The device nodes for `fb2` and `fb3` were also present, but equivalent framebuffer information was not obtained during this investigation.

### Native rendering

These discoveries became particularly useful during the development of my experimental Alvidaa native launcher for VIDAA U06.10.

DirectFB rendering was successfully demonstrated on this model. However, earlier attempts to access certain framebuffer devices encountered errors, including an `ENODEV` error when attempting to access `/dev/fb2`.

This demonstrated that the presence of a framebuffer device node does not necessarily mean it is available for rendering.

Further investigation is required to fully understand the vendor's graphics pipeline, hardware acceleration capabilities and the relationship between the Mali GPU and MStar display interfaces.

## Hardware random number generation

One particular area of interest during my hardware investigation was whether the television possessed a hardware random number generator (HRNG).

I was curious whether the processor or SoC provided a dedicated source of hardware-generated randomness, similar in purpose to the RDRAND instruction found on modern x86 processors.

### Hardware RNG interfaces

I LOVE RNG. Especially HWRNGs. And What I found peculiar is that this model of tv has `/dev/hwrng`...Which is odd.

| Device | Major/minor | what it is |
| --- | --- | --- |
| `/dev/hwrng` | 10, 183 | Linux hardware RNG interface |
| `/dev/random` | 1, 8 | Linux random number interface |
| `/dev/urandom` | 1, 9 | Linux random number interface |

The presence of `/dev/hwrng` initially suggested that hardware random number generation might be something homebrew developers could access on the model.


| Interface | Observed result |
| --- | --- |
| `/sys/class/misc/hw_random/rng_available` | Empty |
| `/sys/class/misc/hw_random/rng_current` | `none` |

No HWRNG provider was selected in this firmware version of Vidaa.
However that doesn't mean that this TV doesnt support any cryptographic homebrew!

### Kernel random number generators

`/proc/crypto` had something cool inside of it.

| Name | Driver | Purpose |
| --- | --- | --- |
| `jitterentropy_rng` | `jitterentropy_rng` | Randomness generation using variations in execution timing |
| `stdrng` | `drbg_nopr_hmac_sha256` | HMAC-SHA256 deterministic random bit generator |

The Jitterentropy RNG! It uses variations in CPU execution timing as a source of randomness, although I haven't confirmed whether it contributes to the system-wide entropy pool

It also includes a HMAC-SHA256 DRBG. 

Speaking of entropy pools...

### Entropy pool

The following values were obtained from `/proc/sys/kernel/random/` during testing:

| Property | Observed value |
| --- | --- |
| Entropy pool size | 4096 bits |
| Available entropy | 376 bits |

This usually means the system could possibly support cryptography, although I have not tested it here particularly.

### Findings

Whilst the Cortex-A53 supports hardware-accelerated cryptographic operations such as AES and SHA-256, these instructions do not themselves provide a hardware source of randomness. Though it is still odd that the TV contains these instructions.

## Linux environment and limitations

Throughout my research, I discovered that VIDAA operates on a relatively minimal and heavily customised embedded Linux environment.

Although obtaining root access provided considerably more control over the television, several limitations became apparent when attempting to develop and run additional software.

### System environment

| Component | Observed value |
| --- | --- |
| Kernel | Linux 4.19.79+ |
| Running architecture | armv7l |
| C library | glibc 2.21 |
| Root filesystem | Read-only SquashFS |
| SELinux enforcement | Permissive |
| Native package manager | Not identified |
| Default PATH | `/usr/sbin:/usr/bin:/sbin:/bin` |

### Available utilities

The stock operating environment provides several conventional Linux utilities, including `cat`, `grep`, `awk`, `sed`, `find`, `ps`, `dd` and `gzip`.

However, other commonly available utilities were either absent or unavailable through the default system PATH.

BusyBox was not available in the original environment, so I installed a separate BusyBox binary within writable persistent storage to provide additional functionality without modifying the original root filesystem.

### Software compatibility

Despite the processor being capable of executing 64-bit ARM instructions, native applications must account for the television's existing 32-bit execution environment.

The relatively old version of glibc also introduces compatibility limitations when attempting to run modern precompiled Linux applications.

Throughout development, separately compiled ARM binaries and additional userspace tools were used to overcome some of these limitations.

### Networking and kernel limitations

Several limitations were encountered during the development of the privacy and on-demand networking implementations.

| Feature | Observed result |
| --- | --- |
| IPv4 iptables | Available |
| Native ip6tables utility | Not found |
| ipset support | Unavailable during testing |
| iptables recent match | Unavailable during testing |
| Standard DRM device nodes | Not present |
| Active hardware RNG provider | None detected |



### Security and maintenance

The television's kernel and C library are considerably older than those used by contemporary Linux distributions...Meaning...

### Year 2038 problem (Y2038)

During testing, I discovered that the kernel's clock_gettime64
system call returned -38 (ENOSYS), indicating that the tested
system call was not implemented.

The stock glibc timestamp conversion also demonstrated the
limitations of signed 32-bit timestamps.

| Test | Result |
| --- | --- |
| Maximum signed 32-bit timestamp | 2038-01-19 03:14:07 UTC |
| Overflowed 32-bit timestamp | 1901-12-13 20:45:52 UTC |
| clock_gettime64 | ENOSYS |

These results demonstrate a Year 2038 limitation in the tested
legacy time interfaces. The television's actual system clock
was not modified during testing.

The behaviour of the entire VIDAA operating system after
January 2038 remains untested.

**Evidence status:** Community reported.
## Summary
The TV is pretty capable of running quite a few amount of stuff! Knowing these hardware I hope future homebrew may be developed for these models!

*And yes. It can run DOOM. I tried.*

## Teardown

The hardware investigation primarily consisted of read-only inspection of Linux system interfaces and offline analysis of previously acquired firmware backups.

Additional diagnostic utilities were used from writable persistent storage without modifying the original firmware partitions.

The television's system clock was not modified during Y2038 testing.

## What this finding includes and leaves out

### Included

- CPU architecture and instruction extensions.
- GPU and framebuffer specifications.
- Memory and storage information.
- Firmware and filesystem layout.
- Hardware RNG and entropy research.
- Linux environment and compatibility limitations.
- Year 2038 research.

### Not included

- Proprietary firmware images or vendor binaries.
- Device-specific identifiers or credentials.
- Unverified hardware specifications.
- Claims regarding cryptographic randomness quality.
- Untested kernel modifications or firmware replacement procedures.

**Evidence status:** Community reported. Unconfirmed hardware capabilities remain untested.

Made with love and the Purest of Bagels!
