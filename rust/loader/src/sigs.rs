//! Finds the game's functions and globals by byte signature: one pass over the code for all of them. Every result is
//! checked before use and cross-checked by fallback signatures.

use crate::game;
use crate::image::Image;
use Kind::{At, Function, Rip, Sites};
use Slot::*;

/// What the loader looks for in the game.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[repr(usize)]
pub enum Slot {
    ConstructObject,
    ViewportInit,
    PakExists,
    LooseFile,
    InputA,
    InputB,
    CVarSet,
    ConsoleState,
    MaxFps,
    SetRes,
    WindowMode,
    GEngine,
    FindSite,
    Camera,
    CutsceneCamera,
}

/// What a slot's address must be.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Expected {
    /// The start of a function (hook target).
    FunctionStart,
    /// A global in .data.
    Global,
    /// A string in .rdata.
    Constant,
    /// A place in the code (byte patch).
    Code,
    /// FindConsoleVariable call sites, which give the console manager's global.
    CallSites,
}

impl Slot {
    pub const COUNT: usize = 15;
    pub const ALL: [Self; Self::COUNT] = [
        ConstructObject,
        ViewportInit,
        PakExists,
        LooseFile,
        InputA,
        InputB,
        CVarSet,
        ConsoleState,
        MaxFps,
        SetRes,
        WindowMode,
        GEngine,
        FindSite,
        Camera,
        CutsceneCamera,
    ];

    /// The name in the log.
    pub fn name(self) -> &'static str {
        match self {
            ConstructObject => "StaticConstructObject",
            ViewportInit => "ViewportInit",
            PakExists => "PakFileExists",
            LooseFile => "AllowLooseFile",
            InputA => "InputA",
            InputB => "InputB",
            CVarSet => "CVarSet",
            ConsoleState => "ConsoleState",
            MaxFps => "MaxFPSPriority",
            SetRes => "SetResCVar",
            WindowMode => "WindowModeStr",
            GEngine => "GEngine",
            FindSite => "FindCVarCallSite",
            Camera => "CameraGetView",
            CutsceneCamera => "CineCameraGetView",
        }
    }

    pub fn expects(self) -> Expected {
        match self {
            MaxFps => Expected::Code,
            SetRes | GEngine => Expected::Global,
            WindowMode => Expected::Constant,
            FindSite => Expected::CallSites,
            _ => Expected::FunctionStart,
        }
    }
}

/// How a match leads to the slot's address.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Kind {
    /// The match plus this many bytes.
    At(usize),
    /// The target of the rip-relative operand or call: displacement and next instruction at these offsets.
    Rip(usize, usize),
    /// The start of the function that contains the match (the game's function table).
    Function,
    /// Every match that looks up a probe CVar is a FindConsoleVariable call site: the name's lea at `name`, the load of
    /// the console manager's global at `load` (`None`: the site only confirms the engine's lookup call).
    Sites { name: usize, load: Option<usize> },
}

/// One way to find a slot's address from a unique byte pattern. A slot's first entry is its primary signature (the
/// function's prologue or the exact site). The entries after it are fallbacks for game builds where the primary no
/// longer matches: the prologue with frame sizes and struct offsets left open, anchors deeper in the function, and
/// references from other code.
pub struct Signature {
    pub slot: Slot,
    pub kind: Kind,
    /// The slot whose function holds the bytes, and their offset in it: the tests lay out a stand-in image from it.
    #[cfg_attr(not(test), allow(dead_code))]
    pub host: (Slot, usize),
    pub pattern: &'static str,
}

const fn sig(slot: Slot, kind: Kind, host: Slot, at: usize, pattern: &'static str) -> Signature {
    Signature { slot, kind, host: (host, at), pattern }
}

/// Made from the Steam build of 10 Feb 2026; every entry is unique there and each slot's entries agree.
#[rustfmt::skip]
pub static SIGNATURES: [Signature; 43] = [
    // StaticConstructObject_Internal
    sig(ConstructObject, At(0), ConstructObject, 0, "48 89 5C 24 18 55 56 57 41 54 41 55 41 56 41 57 48 81 EC A0 01 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 84 24 98 01 00 00"),
    sig(ConstructObject, At(0), ConstructObject, 0, "48 89 5C 24 18 55 56 57 41 54 41 55 41 56 41 57 48 81 EC ?? ?? ?? ?? 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 84 24 ?? ?? ?? ?? F7 81 ?? ?? ?? ?? 80 00 00 10 45 8B F1 44 8B AC 24 ?? ?? ?? ??"),
    sig(ConstructObject, Function, ConstructObject, 0x60, "74 39 48 85 FF 74 30 48 8B C3 48 C1 E8 20"),
    // the viewport client's init: registers two GEngine delegates, then finds its world context
    sig(ViewportInit, At(0), ViewportInit, 0, "48 89 5C 24 10 57 48 83 EC 30 48 8B D9 C6 41 78 00 48 8B 0D ?? ?? ?? ?? 48 8D 05 ?? ?? ?? ?? 48 89 44 24 20 4C 8D 4C 24 20 C7 44 24 28 00 00 00 00"),
    sig(ViewportInit, Function, ViewportInit, 0x3E, "48 81 C1 60 0B 00 00 66 0F 7F 44 24 20 4C 8B C3 E8 ?? ?? ?? ??"),
    sig(ViewportInit, Function, ViewportInit, 0xDC, "75 0D 33 C0 48 8B 5C 24 48 48 83 C4 30 5F"),
    // FPakPlatformFile::FindFileInPakFiles
    sig(PakExists, At(0), PakExists, 0, "4C 89 44 24 18 55 53 56 57 41 54 41 55 41 56 41 57 48 8D 6C 24 E1 48 81 EC 88 00 00 00 45 33 E4 4C 8B F1"),
    sig(PakExists, At(0), PakExists, 0, "4C 89 44 24 18 55 53 56 57 41 54 41 55 41 56 41 57 48 8D 6C 24 E1 48 81 EC ?? ?? ?? ?? 45 33 E4 4C 8B F1 48 83 C1 28"),
    sig(PakExists, Function, PakExists, 0x6D, "49 8B 56 10 4C 8B C6 49 63 CF 48 C1 E1 04"),
    sig(PakExists, Function, PakExists, 0xB2, "74 30 49 8B DE 48 FF C3 66 39 0C 5F 75 F7"),
    // FPakPlatformFile::IsNonPakFilenameAllowed
    sig(LooseFile, At(0), LooseFile, 0, "48 89 5C 24 10 48 89 6C 24 20 56 57 41 56 48 83 EC 30 4C 8B F1 45 33 C0 48 8D 4C 24 20 48 8B F2"),
    sig(LooseFile, Function, LooseFile, 0x73, "41 B8 01 00 00 00 48 8B CE 83 38 FF 40 0F 94 C7"),
    sig(LooseFile, Function, LooseFile, 0x11B, "48 8B 03 48 8B D5 48 8B CB FF 50 60 EB 04"),
    // the game's two input handlers
    sig(InputA, At(0), InputA, 0, "48 89 5C 24 20 55 56 57 41 54 41 55 41 56 41 57 48 8D AC 24 F0 FE FF FF 48 81 EC 10 02 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 85 F0 00 00 00 48 8B 99 38 52 00 00 45 33 ED"),
    sig(InputA, At(0), InputA, 0, "48 89 5C 24 20 55 56 57 41 54 41 55 41 56 41 57 48 8D AC 24 ?? ?? ?? ?? 48 81 EC ?? ?? ?? ?? 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 85 ?? ?? ?? ?? 48 8B 99 ?? ?? ?? ?? 45 33 ED 41 0F B6 78 3C"),
    sig(InputA, Function, InputA, 0xA3, "48 8D 0C 49 48 C1 E1 04 49 03 C8 40 38 39"),
    sig(InputA, Function, InputA, 0x11D, "48 8D 53 10 39 02 74 0D FF C1 48 83 C2 04"),
    sig(InputB, At(0), InputB, 0, "48 89 5C 24 10 55 56 57 41 54 41 55 41 56 41 57 48 8D AC 24 00 FF FF FF 48 81 EC 00 02 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 85 F0 00 00 00 48 8B 99 38 52 00 00 45 33 ED 45 0F B6 70 3C"),
    sig(InputB, At(0), InputB, 0, "48 89 5C 24 10 55 56 57 41 54 41 55 41 56 41 57 48 8D AC 24 ?? ?? ?? ?? 48 81 EC ?? ?? ?? ?? 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 85 ?? ?? ?? ?? 48 8B 99 ?? ?? ?? ?? 45 33 ED 45 0F B6 70 3C"),
    sig(InputB, Function, InputB, 0x93, "48 8D 0C 49 48 C1 E1 04 49 03 C8 44 38 31"),
    // FConsoleVariable<FString>::Set
    sig(CVarSet, At(0), CVarSet, 0, "40 55 56 41 57 48 83 EC 20 48 8B F2 45 8B F8 41 8B D0 48 8B E9 E8 ?? ?? ?? ?? 84 C0 0F 84 ?? ?? ?? ?? 48 89 5C 24 40"),
    sig(CVarSet, Function, CVarSet, 0x35, "74 67 33 C0 48 85 F6 74 1F 66 39 06 74 1A"),
    sig(CVarSet, Function, CVarSet, 0xCC, "BA 08 00 00 00 48 8B 08 80 3C 0A 00 74 2E"),
    // the console's state change (open / closed)
    sig(ConsoleState, At(0), ConsoleState, 0, "48 89 5C 24 18 48 89 7C 24 20 48 89 54 24 10 55 48 8B EC 48 83 EC 40 48 8B 05 ?? ?? ?? ?? 48 8B DA 48 8B F9"),
    sig(ConsoleState, Function, ConsoleState, 0xDA, "48 8B CE FF 50 08 48 8B 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 8B 4F 20"),
    sig(ConsoleState, Function, ConsoleState, 0x1E0, "48 85 C9 74 12 85 C0 74 07 FF C0 89 41 08"),
    // UEngine::SetMaxFPS: cmove eax,ecx picks ECVF_SetByScalability only for a constructor value. The fallback is the
    // mask and the cmove alone: and eax,0FF000000h; cmove eax,ecx.
    sig(MaxFps, At(0), MaxFps, 0x2B, "0F 44 C1 48 8B CB 44 8B C0 0F 28 74 24 20 48 83 C4 30 5B E9 ?? ?? ?? ??"),
    sig(MaxFps, At(5), MaxFps, 0x26, "25 00 00 00 FF 0F 44 C1"),
    // the game's settings code: cmp [r.SetRes CVar],0 ... lea rax,L"wf" ... Printf(L"%dx%d%s") ... Set(ECVF_SetByCode)
    sig(SetRes, Rip(3, 7), SetRes, 0, "4C 39 25 ?? ?? ?? ?? 74 66 48 8D 0D ?? ?? ?? ?? 83 FB 02 48 8D 05 ?? ?? ?? ?? 45 8B CE 48 0F 44 C1 48 8D 15 ?? ?? ?? ?? 48 8D 4C 24 30 48 89 44 24 20"),
    sig(SetRes, Rip(3, 7), SetRes, 0x3A, "48 8B 0D ?? ?? ?? ?? 48 8D 15 ?? ?? ?? ?? 44 39 64 24 38 41 B8 00 00 00 08 48 8B 5C 24 30 48 0F 45 D3 48 8B 01 FF 50 60"),
    sig(WindowMode, Rip(3, 7), SetRes, 0x13, "48 8D 05 ?? ?? ?? ?? 45 8B CE 48 0F 44 C1 48 8D 15 ?? ?? ?? ?? 48 8D 4C 24 30 48 89 44 24 20 45 8B C7 E8 ?? ?? ?? ?? 48 8B 0D ?? ?? ?? ??"),
    sig(WindowMode, Rip(13, 17), SetRes, 0x09, "48 8D 0D ?? ?? ?? ?? 83 FB 02 48 8D 05 ?? ?? ?? ?? 45 8B CE 48 0F 44 C1 48 8D 15 ?? ?? ?? ??"),
    // GEngine: a game function that loads it; fallback: the first load in the viewport client's init
    sig(GEngine, Rip(3, 7), GEngine, 0, "48 8B 05 ?? ?? ?? ?? C6 43 68 00 48 8B 5C 24 30 C6 80 F9 0A 00 00 01 48 83 C4 20 5F C3"),
    sig(GEngine, Rip(3, 7), ViewportInit, 0x11, "48 8B 0D ?? ?? ?? ?? 48 8D 05 ?? ?? ?? ?? 48 89 44 24 20 4C 8D 4C 24 20 C7 44 24 28 00 00 00 00 48 8B FA"),
    // FindConsoleVariable call site: mov rcx,[rip+manager]; mov rax,[rcx]; lea rdx,[rip+name]; call [rax+0x90]
    // fallback: the lea and the call alone still prove the lookup slot (0x90), and the manager's global then comes
    // from FConsoleVariable<FString>::Set, which loads it too (IConsoleManager::Get())
    sig(FindSite, Sites { name: 10, load: Some(0) }, FindSite, 0, "48 8B 0D ?? ?? ?? ?? 48 8B 01 48 8D 15 ?? ?? ?? ?? FF 90 90 00 00 00"),
    sig(FindSite, Sites { name: 0, load: None }, FindSite, 10, "48 8D 15 ?? ?? ?? ?? FF 90 90 00 00 00"),
    sig(FindSite, Rip(3, 7), CVarSet, 0x9E, "48 8B 1D ?? ?? ?? ?? 44 8B 75 18 48 85 DB 75 0C E8 ?? ?? ?? ?? 48 8B 1D ?? ?? ?? ??"),
    // UCameraComponent::GetCameraView(this, DeltaTime, FMinimalViewInfo& View): every camera's FOV passes here.
    // Third entry: the Super::GetCameraView call in UCineCameraComponent::GetCameraView.
    sig(Camera, At(0), Camera, 0, "4C 8B DC 55 56 57 49 8D AB B8 FE FF FF 48 81 EC 30 02 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 85 80 00 00 00 F6 81 C4 02 00 00 04"),
    sig(Camera, At(0), Camera, 0, "4C 8B DC 55 56 57 49 8D AB ?? ?? ?? ?? 48 81 EC ?? ?? ?? ?? 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 85 ?? ?? ?? ?? F6 81 ?? ?? ?? ?? 04 49 8B F0"),
    sig(Camera, Rip(39, 43), CutsceneCamera, 0, "48 89 5C 24 08 57 48 83 EC 30 0F 29 74 24 20 49 8B D8 0F 28 F1 48 8B F9 E8 ?? ?? ?? ?? 4C 8B C3 0F 28 CE 48 8B CF E8 ?? ?? ?? ??"),
    sig(Camera, Function, Camera, 0x5E3, "0F C6 F5 FF 0F 28 C6 0F 59 C2 0F C6 D2 B1"),
    // UCineCameraComponent::GetCameraView: UpdateCameraLens(); Super::GetCameraView(); (cutscene cameras)
    sig(CutsceneCamera, At(0), CutsceneCamera, 0, "48 89 5C 24 08 57 48 83 EC 30 0F 29 74 24 20 49 8B D8 0F 28 F1 48 8B F9 E8 ?? ?? ?? ?? 4C 8B C3 0F 28 CE 48 8B CF E8 ?? ?? ?? ?? 48 8B 07 4C 8B C3 0F 28 CE 48 8B CF"),
    sig(CutsceneCamera, Function, CutsceneCamera, 0x3C, "0F 28 74 24 20 48 83 C4 30 5F 48 FF A0 28 05 00 00"),
];

/// A pattern like "48 8B ?? 05", anchored on its rarest run of 4 fixed bytes: the scan compares the rest only there.
pub struct Pattern {
    /// Value and mask of each byte (mask 0: any byte).
    bytes: Vec<(u8, u8)>,
    anchor: usize,
}

/// Rough weight of a byte in x64 code: anchors start on rare bytes, so the scan seldom stops for a compare.
fn weight(byte: u8) -> u32 {
    match byte {
        0x00 | 0x48 | 0x8B | 0x89 | 0xFF | 0x24 | 0x4C | 0x0F | 0xCC => 4,
        0x41 | 0x8D | 0x44 | 0xE8 | 0x40 | 0x49 | 0x45 | 0x85 | 0x83 | 0x01 | 0x10 | 0x20 | 0xC0 | 0x74 | 0x75 => 2,
        _ => 1,
    }
}

impl Pattern {
    /// `None` for a text that isn't a pattern, or one without 4 fixed bytes in a row.
    pub fn compile(text: &str) -> Option<Self> {
        let byte = |token: &str| match token {
            "??" => Some((0, 0)),
            _ if token.len() == 2 => Some((u8::from_str_radix(token, 16).ok()?, 0xFF)),
            _ => None,
        };
        let bytes: Vec<_> = text.split_ascii_whitespace().map(byte).collect::<Option<_>>()?;
        let runs = bytes.windows(4).enumerate().filter(|(_, run)| run.iter().all(|(_, mask)| *mask != 0));
        let cost = |run: &[(u8, u8)]| {
            let [a, b, c, d] = [0, 1, 2, 3].map(|i| weight(run[i].0));
            2 * (a + b) + c + d
        };
        let (anchor, _) = runs.min_by_key(|(_, run)| cost(run))?;
        Some(Self { bytes, anchor })
    }

    pub fn len(&self) -> usize {
        self.bytes.len()
    }

    #[cfg(test)]
    pub fn bytes(&self) -> &[(u8, u8)] {
        &self.bytes
    }

    fn anchor_bytes(&self) -> [u8; 4] {
        [0, 1, 2, 3].map(|i| self.bytes[self.anchor + i].0)
    }

    fn matches(&self, code: &[u8]) -> bool {
        code.len() == self.len() && code.iter().zip(&self.bytes).all(|(c, (value, mask))| c & mask == *value)
    }
}

/// Finds every pattern in one pass and calls `hit` with its index and the offset of the match, in address order.
fn find_all(code: &[u8], patterns: &[Pattern], mut hit: impl FnMut(usize, usize)) {
    // The first two bytes of an anchor lead to the first pattern with them (index + 1), `next` to the others.
    let mut first = vec![0u8; 1 << 16];
    let mut next = vec![0u8; patterns.len()];
    let anchors: Vec<[u8; 4]> = patterns.iter().map(Pattern::anchor_bytes).collect();
    for (i, anchor) in anchors.iter().enumerate().rev() {
        let head = &mut first[usize::from(u16::from_le_bytes([anchor[0], anchor[1]]))];
        next[i] = std::mem::replace(head, i as u8 + 1);
    }
    for (at, window) in code.windows(4).enumerate() {
        let mut k = first[usize::from(u16::from_le_bytes([window[0], window[1]]))];
        while k != 0 {
            let i = usize::from(k - 1);
            k = next[i];
            let pattern = &patterns[i];
            if window == anchors[i]
                && let Some(start) = at.checked_sub(pattern.anchor)
                && code.get(start..start + pattern.len()).is_some_and(|c| pattern.matches(c))
            {
                hit(i, start);
            }
        }
    }
}

/// What the signatures say about one slot.
#[derive(Clone, Copy, Debug, Default)]
pub struct Found {
    /// The address to use.
    pub address: Option<usize>,
    /// The signature that gave it: 0 = the primary, 1.. = a fallback.
    pub nth: usize,
    /// Two signatures point to different places.
    pub conflict: bool,
    /// What the first signature with a result says, used or not.
    pub seen: Option<usize>,
    /// Only a fallback has it, and fallbacks are off.
    pub held: bool,
    /// The function already starts with another mod's jump.
    pub taken: bool,
}

/// Matches of one signature.
#[derive(Clone, Copy, Debug, Default)]
pub struct Hits {
    pub count: usize,
    first: usize,
}

pub struct Scan {
    /// One for each of `SIGNATURES`.
    pub hits: [Hits; SIGNATURES.len()],
    /// Where the call sites load the console manager's global.
    pub sites: Vec<usize>,
    found: [Found; Slot::COUNT],
}

impl Scan {
    /// Every signature of a slot is asked. The primary gives the address; a fallback stands in when the primary finds
    /// nothing and `fallbacks` is on. Signatures that lead to different places are a conflict: on a listed build the
    /// primary stands (it was made on that build); in every other case nobody knows which is right, so the slot stays
    /// empty and its feature off. A function another mod has hooked is left to that mod.
    pub fn new(image: &Image, listed: bool, fallbacks: bool) -> Self {
        let mut scan = Self { hits: [Hits::default(); _], sites: Vec::new(), found: [Found::default(); _] };
        let patterns: Vec<Pattern> = SIGNATURES.iter().filter_map(|s| Pattern::compile(s.pattern)).collect();
        if patterns.len() != SIGNATURES.len() {
            crate::logln!("internal: bad signature; none is used");
            return scan;
        }
        find_all(image.code(), &patterns, |i, offset| {
            let at = image.text.start + offset;
            if let Sites { name, load } = SIGNATURES[i].kind {
                let text = image.rip_target(at + name, 3, 7);
                if !text.is_some_and(|t| game::PROBE_CVARS.iter().any(|probe| image.wide_eq(t, probe))) {
                    return; // looks up another CVar
                }
                scan.sites.extend(load.map(|load| at + load));
            }
            let hits = &mut scan.hits[i];
            if hits.count == 0 {
                hits.first = at;
            }
            hits.count += 1;
        });
        for slot in Slot::ALL {
            let mut f = Found::default();
            for (nth, (i, _)) in signatures_of(slot).enumerate() {
                let Some(address) = scan.candidate(image, i) else { continue };
                match f.seen {
                    None => (f.seen, f.nth) = (Some(address), nth),
                    Some(seen) => f.conflict |= seen != address,
                }
            }
            if let Some(seen) = f.seen
                && (!f.conflict || (listed && f.nth == 0))
            {
                if f.nth > 0 && slot.expects() == Expected::FunctionStart && is_detour(image, seen) {
                    f.taken = true;
                } else if f.nth > 0 && !fallbacks {
                    f.held = true;
                } else {
                    f.address = f.seen;
                }
            }
            scan.found[slot as usize] = f;
        }
        scan
    }

    pub fn found(&self, slot: Slot) -> &Found {
        &self.found[slot as usize]
    }

    pub fn address(&self, slot: Slot) -> Option<usize> {
        self.found(slot).address
    }

    /// Matches of a slot's primary signature (for the log: why nothing was found).
    pub fn primary_hits(&self, slot: Slot) -> usize {
        signatures_of(slot).next().map_or(0, |(i, _)| self.hits[i].count)
    }

    /// The address a signature gives: one match only, and the result must be what its slot calls for.
    pub fn candidate(&self, image: &Image, index: usize) -> Option<usize> {
        let Hits { count: 1, first } = self.hits[index] else { return None };
        let signature = &SIGNATURES[index];
        let address = match signature.kind {
            At(offset) => first + offset,
            Rip(operand, next) => image.rip_target(first, operand, next)?,
            Function => image.function_start(first)?,
            Sites { .. } => return None,
        };
        let fits = match signature.slot.expects() {
            Expected::FunctionStart => {
                image.text.contains(&address)
                    && (!image.has_functions() || image.function_start(address) == Some(address))
            }
            Expected::Global | Expected::CallSites => image.in_data(address),
            Expected::Constant => image.rdata.contains(&address),
            Expected::Code => image.text.contains(&address),
        };
        fits.then_some(address)
    }
}

/// The signatures of a slot with their indexes, the primary first.
pub fn signatures_of(slot: Slot) -> impl Iterator<Item = (usize, &'static Signature)> {
    SIGNATURES.iter().enumerate().filter(move |(_, s)| s.slot == slot)
}

/// True when a function starts with a jump out: another mod's hook (FFVIIHook patches the same functions).
fn is_detour(image: &Image, function: usize) -> bool {
    matches!(
        image.bytes(function, 12),
        Some([0xE9 | 0xEB, ..] | [0xFF, 0x25, ..] | [0x48, 0xB8, _, _, _, _, _, _, _, _, 0xFF, 0xE0])
    )
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn patterns() {
        let p = Pattern::compile("48 8B ?? 11 22 33 44 48").unwrap();
        assert_eq!((p.len(), p.anchor), (8, 3), "anchored on the rarest run");
        assert!(p.matches(&[0x48, 0x8B, 0xFF, 0x11, 0x22, 0x33, 0x44, 0x48]));
        assert!(!p.matches(&[0x48, 0x8B, 0xFF, 0x11, 0x22, 0x33, 0x44, 0x49]));
        for bad in ["", "48 8B ?? 05", "48 8B 05 1", "48 8B 05 XX 11", "123 48 48 48 48"] {
            assert!(Pattern::compile(bad).is_none(), "{bad}");
        }
        assert!(SIGNATURES.iter().all(|s| Pattern::compile(s.pattern).is_some()));
    }

    #[test]
    fn finds_every_match() {
        let patterns = ["11 22 33 44", "?? 11 22 33 44 55", "11 22 AA BB"].map(|p| Pattern::compile(p).unwrap());
        let code = [0x11, 0x22, 0x33, 0x44, 0x55, 0x11, 0x22, 0x33, 0x44, 0x55, 0x11, 0x22, 0xAA, 0xBB];
        let mut hits = Vec::new();
        find_all(&code, &patterns, |i, at| hits.push((i, at)));
        assert_eq!(hits, [(0, 0), (0, 5), (1, 4), (2, 10)], "also at both ends, and not beyond them");
        find_all(&code[..3], &patterns, |_, _| panic!("too short for any"));
    }
}
