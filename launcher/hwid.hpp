#pragma once

#include <string>
#include <string_view>

// The machine fingerprint sent with a license key.
//
// Read from HKLM\SOFTWARE\Microsoft\Cryptography\MachineGuid. That value is
// written once when Windows is installed and survives reboots, hardware changes
// and network changes, which is what a per-machine license needs.
//
// The alternatives were rejected for concrete reasons, not preference:
//
//   MAC address      changes with a VPN, a dock, or a disabled adapter, so a
//                    paying user would be locked out by ordinary use
//   volume serial    changes on reformat and is trivially spoofable, giving both
//                    false positives and a weak lock
//   SMBIOS UUID      stable, but reading it needs WMI or a raw firmware table and
//                    returns a vendor placeholder on many consumer boards
//
// MachineGuid is not a security boundary. It is a stable identifier that makes
// casual key sharing inconvenient; anyone who can edit the registry can change
// it. It is reported as read, without hashing, so that a support conversation
// can compare the value a user has against the value the server recorded. If it
// is ever sent to a server, that server sees it in the clear -- a deliberate
// choice, since a hash would make the support case impossible to diagnose and
// would not stop a determined attacker either way.
namespace hwid
{
    // Returns the MachineGuid, or an empty string when it cannot be read.
    //
    // An empty result is not an error to swallow: the caller decides whether to
    // refuse the launch or to validate without binding. The licensing model
    // forwards the empty value and lets the server apply its own policy, rather
    // than this function inventing a fallback identifier that would silently
    // differ between machines.
    [[nodiscard]] std::string machine_guid( );

    // True when the value looks like a GUID: 36 characters, hyphens in the
    // canonical positions. A truncated or malformed read is worth rejecting
    // before it reaches a server, because a short value would be stable-but-wrong
    // and would bind a license to a value no other build of the code produces.
    [[nodiscard]] bool looks_like_guid( std::string_view value );
}
