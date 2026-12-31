**Research and documentation:** [@PureBreadBagel](https://github.com/PureBreadBagel)  
**Research period:** November–December 2026  
**Evidence status:** Community reported.

# Root research — Toshiba/Vestel VIDAA U06.10
"To Root or To Not"

## Background
I had originally found a Twitter post on how someone had modded thier Smart TV with just using AI, and then after I looked up more information I had found Alvidaa. One of the only documented root research for VIDAA that I know of.
And later down the line I had discovered that VIDAA was not really "Private". Sending information to other streaming services and platforms. Also there was some mentions about Automatic Content Recognition (ACR). I don't know if Vidaa uses this but it was a potential concern. And I had kind of wanted to eliminate this because I mostly only use my TV for HDMI.

At the beginning of this research, this model was totally not on the list for the models tested!
So I had got my TV up and running and...Looked through the documented methods!

Knowing me, I am a fanatic when it comes to modding things, as I have modded many of my consoles, whats to say to add in a TV to the list?
## Initial rooting attempts
The initial investigation was focused on wether existing VIDAA methods that were already in the Alvidaa Repo was applicable to my TV. It is a Toshiba TV and I was curious to see if Toshiba was supported.

Though intially, I had tried one method to root my TV in Novemember 2026 that was using existing methods documented by the Alvidaa repo, although the difference between U6.10 implementation had presented a LOT of difficulties.

The first thing I had to do was create an HTML document that listed all of the JavaScript documents that the Chromium 88 browser (this TV firmwares Web Browser app) would allow me to access. I had noticed a function called WebSDK_createFileRequest and believed I could use it to create .sh scripts to hijack the boot script process.

Unfortunatley for me however, WebSDK_createFileRequesreturned empty responses. I believed it had to do with because it wasn't redirecting its requests to the Vidda servers but I had gained similar results.

So the WebSDK method was not successful for me. Though I don't think my failed attempts is enough evidence to say that its fully 100% BLOCKED.

I had then went into another method of IPK installation. But I had rechecked my availible JavaScript interfaces and it wasnt exposed to the Webkit. 

This means that IPK wasnt availible in the normal browser I am afraid.

Then I had tried to use the VIDAA DevKit, which is a secret app that you can install if you press a number combination on the Home Screen. 
I wasn't able to use the DevKit as it requires a code from Vidaa themselves to use. So it was also BLOCKED for me since I was not a "developer" in Vidaas eyes.

I had written a README.md and all my previous findings in the Versions Directory of my unsuccessful attempts.

To be honest, I honestly thought after the failures of the two methods I thought about giving up and putting it as BLOCKED.

But then I tried one more thing. /var/local/otaTest.sh
It was documented on other models as a potential method for persistent privileged root since it runs every boot.

## SSH bootstrap development
I had found the investigation of an existing boot hook. I coded myself a SSH bootstrap as an attempt to root my TV. I used Dropbear as a lightweight SSH server because this TV model is ARMv7!

unfortunately, getting Dropbear to work wasn't as simple as I had originally expected. I went through several revisions of the SSH bootstrap, encountering issues with directory permissions and SSH authentication.

I had way too much bugs while I was looking into how SSH works. But I had successfully established an SSH connection to my TV using Ed25519 public-key authentication over port 2222!!! 
Whilst SSH authentication worked, attempting to open an interactive shell resulted in PTY allocation and shell request failures. Fortunately, non-interactive command execution worked, which was enough to continue my research.
For security purposes, I also restricted SSH access through the television's firewall to my authorised computer.
## Authentication and network security
When you gain root on a TV, you don't want any random IP to know and access this TV...

Rather than using password-based authentication, I opted to use Ed25519 public-key authentication, with the private key protected by a passphrase and stored on my computer.

SSH authenticates the private key holder and for my use case its all I need.
## Root verification


Alot of modern Linux Commands were not available on this firmware, I was hoping that the 'id' command existed on this firmware but it didnt work. I instead inspected /proc/self/status to determine the user and group identities of the running process.

The following output was returned:

Uid: 0 0 0 0
Gid: 0 0 0 0

This means that the process executing my SSH commands was running with both user ID and group ID 0.

For those unfamiliar with Linux permissions, UID 0 represents the root user!!

After numerous unsuccessful attempts, I had finally achieved root access on my Toshiba VIDAA U06.10 television!

## Persistence testing
Since I had installed this SSH hook script to the boot script of my Vidaa firmware, the SSH server will run at every boot. 

To test if this worked. I preformed a cold reboot by shutting down the TVs power supply and reconnecting it after 30 seconds.

After the TV rebooted, I had looked at the /proc/self/status once again and was able to confidently say that UID and GID was 0!

## Known limitations
Although persistent root access was successfully achieved, there were still some limitations with the current implementation.

Interactive SSH sessions were unavailable due to PTY allocation and shell request failures. However, non-interactive command execution worked correctly. This was good enough for further research of the firmware and was not considered a priority. 

Several common Linux utilities were missing from the stock firmware, which made further investigation slightly more difficult.

The root filesystem was mounted as read-only SquashFS, limiting direct modifications to the operating system.

The rooting method has only been tested on my particular television running firmware V0000.06.10S.N1222. Compatibility with other Toshiba or VIDAA U6 televisions will have to be documented by somebody else that has that firmware.

Persistence across firmware updates and factory resets has not been tested.

Despite these limitations, the available root access was sufficient to continue researching the television and eventually begin development of native Alvidaa support.

## Teardown and recovery
When I was developing all of this. I had put recovery at first of mostly anything.
Root access is dangerous no matter what you do, so I always wanted to have an emergency button just incase stuff hit the fan.

Since I had SSH and it relies on persistent storage, no replacement firmware was flashed and the read only root file system remained unmodified.

Removing the SSH bootstrap would mean I have to restore the Original Boot Hook and removing the SSH files along with the firewall rules.

I had also dumped the TVs eMMC storage and both of its boot partitions and verified them with SHA-256 just to be safe.

Although I do have these backups, a complete firmware restoration was not needed during this rooting process and I have not tested a backup restoration.
Neither a full firmware restoration nor complete root removal has been tested.
## What this finding includes and leaves out
This finding documents the research into obtaining persistent root access on the Toshiba/Vestel VS1165UD1_0400 running VIDAA U06.10.

**Included**

Previous unsuccessful rooting attempts.

Investigation of the existing firmware boot hook.

SSH bootstrap development and its limitations.

Authentication and network security measures.

Successful root verification and persistence testing.

Recovery precautions and firmware backup verification.

**Not included**

Executable rooting payloads or complete exploitation instructions.

Private SSH keys, authentication credentials or device-specific identifiers.

Proprietary firmware images or vendor binaries.

Untested firmware restoration instructions.

Made with love and the Purest of Bagels.
