// Labels the Sony SDK functions that sce-symbol-scanner found (data/sce_symbols.csv) in SLUS_212.84.
//
// For each scanner address: renames the function that starts there, or creates it (disassembling first when the
// bytes are still undefined; a start inside another function splits it), adds the other names matched at that
// address as secondary labels, tags it SCE_<lib> and writes a plate comment. Idempotent: a second run with the same
// CSV changes nothing.
//
// Primary name at an address with several scanner names (see choosePrimary):
//   1. OVERRIDES below (byte-identical collisions resolved from the call sites),
//   2. a name that was not suffixed for being a duplicate (see below),
//   3. a name in RUNTIME_HANDLER_NAMES of PS2Recomp's ExportPS2Functions.java (exact, then without leading "_"),
//   4. a name without leading "_" and not an "RFUnnn" placeholder, then any non-RFU name,
//   5. CSV order.
// A name found at several addresses keeps its plain form at the lowest address; the others get _2, _3, ...
// Existing names: analyzer (ANALYSIS) function names and labels at these addresses are replaced, since the EE
// extension names syscall stubs by number only; USER_DEFINED/IMPORTED function names are kept as labels.
// Names are written as USER_DEFINED so that re-analysis does not replace them.
//
// Arguments (all optional, any order):
//   csv=<path>       scanner CSV (address,name,size,lib,sha1,unused; no header).
//                    Default: <ReUnite>/data/sce_symbols.csv
//   exporter=<path>  ExportPS2Functions.java to read RUNTIME_HANDLER_NAMES from. Default:
//                    <ReUnite>/../_reference/urban-reign-recomp/runtime/ps2xRecomp/tools/ghidra/ExportPS2Functions.java
//   dryrun           report what would change, change nothing
// Paths may contain spaces: an argument that does not start a new option continues the previous one (the Ghidra
// MCP splits script arguments on whitespace).
//
// Part of ReUnite (GPL-3.0).
// @category ReUnite

import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.address.AddressSetView;
import ghidra.program.model.listing.Data;
import ghidra.program.model.listing.Function;
import ghidra.program.model.listing.FunctionTag;
import ghidra.program.model.listing.Instruction;
import ghidra.program.model.mem.MemoryBlock;
import ghidra.program.model.symbol.SourceType;
import ghidra.program.model.symbol.Symbol;
import ghidra.program.model.symbol.SymbolType;

import java.io.File;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.Comparator;
import java.util.HashSet;
import java.util.LinkedHashMap;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.TreeMap;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

public class LabelSceSymbols extends GhidraScript {

    private static final String COMMENT_MARKER = "SCE ";
    private static final String SUSPECT_TAG = "SCE_suspect";

    // Byte-identical scanner collisions, resolved by how the game calls them. Value: {primary, reason}.
    // All other scanner names at these addresses are dropped (listed in the plate comment).
    private static final Map<Long, String[]> OVERRIDES = new TreeMap<>(Map.of(
        0x33D400L, new String[] { "AddIntcHandler",
            "AddIntcHandler2 is the same syscall 0x10 stub; the only call (0x395A28) passes 3 arguments" },
        0x33D410L, new String[] { "AddIntcHandler2",
            "AddIntcHandler is the same syscall 0x10 stub; all 5 calls pass a 4th argument in a3" },
        0x33DDE0L, new String[] { "close",
            "the close/ioctl/lseek dummies are byte-identical (return -1); the only caller (0x3EE764) is a "
                + "1-argument _close_r-style wrapper" },
        0x33DDE8L, new String[] { "lseek",
            "the close/ioctl/lseek dummies are byte-identical (return -1); the only caller (0x3EE824) is a "
                + "3-argument _lseek_r-style wrapper" }));

    // Isolated hits far from the linked SDK library blocks: most likely game/engine functions that happen to be
    // byte-identical to a small SDK function. Still labelled, but tagged SCE_suspect.
    private static final Map<Long, String> SUSPECTS = new TreeMap<>(Map.of(
        0x1819A8L, "isolated libmtap hit in game code (libmtap is at 0x3E1960-0x3E1CB8)",
        0x3A0480L, "isolated libmc hit in engine code (libmc is at 0x3D60E8-0x3D6DB8)",
        0x3A5418L, "isolated libmc hit in engine code (libmc is at 0x3D60E8-0x3D6DB8)",
        0x3C2D38L, "only libeenet hit; the game does not link libeenet"));

    private static final class Site {
        final long addr;
        final List<String> names = new ArrayList<>();      // scanner names, CSV order
        final Map<String, String> finalNames = new LinkedHashMap<>(); // scanner name -> unique name
        final Set<String> libs = new LinkedHashSet<>();
        final Set<Integer> sizes = new LinkedHashSet<>();
        final List<String> dropped = new ArrayList<>();
        String overrideReason;
        String primary;
        final List<String> secondary = new ArrayList<>();

        Site(long addr) {
            this.addr = addr;
        }

        int size() {
            return sizes.stream().max(Integer::compare).orElse(0);
        }
    }

    private Set<String> runtimeNames;
    private boolean dryRun;

    // ---------------------------------------------------------------------------------------------------------
    // Arguments and input

    private Map<String, String> parseArgs() {
        Map<String, String> opts = new LinkedHashMap<>();
        String key = null;
        for (String arg : getScriptArgs()) {
            if (arg.equals("dryrun")) {
                opts.put("dryrun", "1");
                key = null;
            }
            else if (arg.startsWith("csv=") || arg.startsWith("exporter=")) {
                key = arg.substring(0, arg.indexOf('='));
                opts.put(key, arg.substring(arg.indexOf('=') + 1));
            }
            else if (key != null) {
                opts.put(key, opts.get(key) + " " + arg);
            }
            else {
                throw new IllegalArgumentException("Unknown argument: " + arg);
            }
        }
        return opts;
    }

    private static Set<String> loadRuntimeNames(File exporter) throws Exception {
        String src = Files.readString(exporter.toPath(), StandardCharsets.UTF_8);
        int decl = src.indexOf("RUNTIME_HANDLER_NAMES = ");
        int open = decl < 0 ? -1 : src.indexOf("Arrays.asList(", decl);
        int close = open < 0 ? -1 : src.indexOf("));", open);
        if (close < 0) {
            throw new IllegalStateException("RUNTIME_HANDLER_NAMES not found in " + exporter);
        }
        Set<String> names = new HashSet<>();
        Matcher m = Pattern.compile("\"([^\"]+)\"").matcher(src.substring(open, close));
        while (m.find()) {
            names.add(m.group(1));
        }
        if (names.size() < 100) {
            throw new IllegalStateException("Only " + names.size() + " runtime names parsed from " + exporter);
        }
        return names;
    }

    private static List<Site> loadCsv(File csv, int[] rowCount) throws Exception {
        Map<Long, Site> byAddr = new TreeMap<>();
        int rows = 0;
        for (String line : Files.readAllLines(csv.toPath(), StandardCharsets.UTF_8)) {
            line = line.replace("\uFEFF", "").trim(); // the scanner writes a UTF-8 BOM
            if (line.isEmpty()) {
                continue;
            }
            String[] f = line.split(",");
            if (f.length < 4) {
                throw new IllegalStateException("Bad CSV row: " + line);
            }
            rows++;
            long addr = Long.parseLong(f[0].trim(), 16);
            Site site = byAddr.computeIfAbsent(addr, Site::new);
            String name = f[1].trim();
            if (!site.names.contains(name)) {
                site.names.add(name);
            }
            site.sizes.add(Integer.parseInt(f[2].trim()));
            site.libs.add(f[3].trim());
        }
        rowCount[0] = rows;
        return new ArrayList<>(byAddr.values());
    }

    // ---------------------------------------------------------------------------------------------------------
    // Naming policy

    // Same rule as ExportPS2Functions.resolveRuntimeHandlerName.
    private String resolveRuntime(String name) {
        if (runtimeNames.contains(name)) {
            return name;
        }
        if (name.startsWith("_") && name.length() > 1 && runtimeNames.contains(name.substring(1))) {
            return name.substring(1);
        }
        if (!name.startsWith("_") && runtimeNames.contains("_" + name)) {
            return "_" + name;
        }
        return "";
    }

    private void assignNames(List<Site> sites) {
        for (Site site : sites) {
            String[] override = OVERRIDES.get(site.addr);
            if (override != null) {
                if (!site.names.contains(override[0])) {
                    throw new IllegalStateException(String.format("Override %s is not a scanner name at 0x%08X",
                        override[0], site.addr));
                }
                for (String name : site.names) {
                    if (!name.equals(override[0])) {
                        site.dropped.add(name);
                    }
                }
                site.names.removeAll(site.dropped);
                site.overrideReason = override[1];
            }
        }

        // Duplicate names: the lowest address keeps the plain name.
        Set<String> scannerNames = new HashSet<>();
        Map<String, List<Site>> byName = new LinkedHashMap<>();
        for (Site site : sites) { // sites are sorted by address
            for (String name : site.names) {
                scannerNames.add(name);
                byName.computeIfAbsent(name, k -> new ArrayList<>()).add(site);
            }
        }
        Set<String> used = new HashSet<>(scannerNames);
        for (Map.Entry<String, List<Site>> e : byName.entrySet()) {
            List<Site> list = e.getValue();
            list.get(0).finalNames.put(e.getKey(), e.getKey());
            int n = 2;
            for (int i = 1; i < list.size(); i++) {
                String unique;
                do {
                    unique = e.getKey() + "_" + n++;
                } while (used.contains(unique));
                used.add(unique);
                list.get(i).finalNames.put(e.getKey(), unique);
            }
        }

        for (Site site : sites) {
            site.primary = choosePrimary(site);
            for (String name : site.names) {
                String unique = site.finalNames.get(name);
                if (!unique.equals(site.primary)) {
                    site.secondary.add(unique);
                }
            }
        }
    }

    private String choosePrimary(Site site) {
        if (site.overrideReason != null) {
            return site.finalNames.get(OVERRIDES.get(site.addr)[0]);
        }
        List<String> candidates = new ArrayList<>(site.names);
        candidates.sort(Comparator
            .comparingInt((String n) -> site.finalNames.get(n).equals(n) ? 0 : 1)
            .thenComparingInt(n -> runtimeNames.contains(n) ? 0 : !resolveRuntime(n).isEmpty() ? 1 : 2)
            .thenComparingInt(n -> n.startsWith("RFU") ? 2 : n.startsWith("_") ? 1 : 0)
            .thenComparingInt(site.names::indexOf));
        return site.finalNames.get(candidates.get(0));
    }

    private String plateComment(Site site) {
        StringBuilder sb = new StringBuilder();
        sb.append(COMMENT_MARKER).append(String.join("/", site.libs)).append(": ").append(site.primary)
            .append("  (sce-symbol-scanner, ").append(site.size()).append(" bytes)");
        if (!site.secondary.isEmpty()) {
            sb.append("\nAlso matches: ").append(String.join(", ", site.secondary));
        }
        if (!site.dropped.isEmpty()) {
            sb.append("\nNot ").append(String.join("/", site.dropped)).append(": ").append(site.overrideReason);
        }
        String suspect = SUSPECTS.get(site.addr);
        if (suspect != null) {
            sb.append("\nSuspect: ").append(suspect);
        }
        return sb.toString();
    }

    // ---------------------------------------------------------------------------------------------------------
    // Ghidra helpers

    private static boolean isControlTransfer(long w) {
        int op = (int) (w >>> 26) & 63, rs = (int) (w >>> 21) & 31, rt = (int) (w >>> 16) & 31, fn = (int) w & 63;
        return op == 2 || op == 3 || (op >= 4 && op <= 7) || (op >= 0x14 && op <= 0x17) ||
            (op == 1 && (rt <= 3 || (rt >= 16 && rt <= 19))) || (op == 0 && (fn == 8 || fn == 9)) ||
            ((op == 0x11 || op == 0x12) && rs == 8);
    }

    private Long readWord(Address a) {
        try {
            return getInt(a) & 0xFFFFFFFFL;
        }
        catch (Exception e) {
            return null;
        }
    }

    private static boolean hasSymbolNamed(Symbol[] symbols, String name) {
        for (Symbol s : symbols) {
            if (s.getName().equals(name)) {
                return true;
            }
        }
        return false;
    }

    // ---------------------------------------------------------------------------------------------------------

    @Override
    public void run() throws Exception {
        Map<String, String> opts = parseArgs();
        dryRun = opts.containsKey("dryrun");
        File root = new File(getSourceFile().getAbsolutePath()).getParentFile().getParentFile().getParentFile();
        File csv = new File(opts.getOrDefault("csv", new File(root, "data/sce_symbols.csv").getPath()));
        File exporter = new File(opts.getOrDefault("exporter", new File(root,
            "../_reference/urban-reign-recomp/runtime/ps2xRecomp/tools/ghidra/ExportPS2Functions.java").getPath()));
        runtimeNames = loadRuntimeNames(exporter.getCanonicalFile());

        int[] rowCount = new int[1];
        List<Site> sites = loadCsv(csv, rowCount);
        assignNames(sites);
        Set<String> uniqueNames = new HashSet<>();
        sites.forEach(s -> uniqueNames.addAll(s.names));
        sites.forEach(s -> uniqueNames.addAll(s.dropped));

        int renamed = 0, unchanged = 0, sourceUpgraded = 0, created = 0, disassembled = 0, labels = 0, tags = 0,
            comments = 0;
        List<String> skipped = new ArrayList<>(), failed = new ArrayList<>(), splits = new ArrayList<>(),
            keptNames = new ArrayList<>(), foreignComments = new ArrayList<>(), renamedNonDefault = new ArrayList<>(),
            thunks = new ArrayList<>(), removedLabels = new ArrayList<>();
        // Pass 1: check every address and create the missing functions. Creating a function can turn an existing one
        // into a thunk with a default name (0x345CE0 __pure_virtual jumps to 0x3477A0 __terminate), so naming waits
        // for pass 2.
        List<Site> labelled = new ArrayList<>();
        Set<Long> createdHere = new HashSet<>();
        for (Site site : sites) {
            monitor.checkCancelled();
            Address a = toAddr(site.addr);
            String where = String.format("0x%08X %s", site.addr, site.primary);
            MemoryBlock block = getMemoryBlock(a);
            if (block == null || !block.isInitialized() || !block.isExecute()) {
                skipped.add(where + ": not in initialized executable memory (" +
                    (block == null ? "unmapped" : block.getName()) + ")");
                continue;
            }
            if (block.getName().toLowerCase().contains("vu")) {
                skipped.add(where + ": in VU microcode block " + block.getName());
                continue;
            }
            if ((site.addr & 3) != 0) {
                skipped.add(where + ": misaligned");
                continue;
            }
            Instruction insn = getInstructionAt(a);
            Long previous = readWord(a.subtract(4));
            if ((insn != null && insn.isInDelaySlot()) || (previous != null && isControlTransfer(previous))) {
                skipped.add(where + String.format(": branch delay slot (previous word %08X)", previous));
                continue;
            }
            Data data = getDataContaining(a);
            if (data != null && data.isDefined()) {
                skipped.add(where + ": defined data " + data.getDataType().getName() + " at " + data.getAddress());
                continue;
            }
            if (getFunctionAt(a) == null) {
                Function container = getFunctionContaining(a);
                if (container != null) {
                    splits.add(String.format("%s: split out of %s @ 0x%08X", where, container.getName(),
                        container.getEntryPoint().getOffset()));
                }
                if (insn == null) {
                    disassembled++;
                    if (!dryRun && (!disassemble(a) || getInstructionAt(a) == null)) {
                        failed.add(where + ": disassembly failed");
                        continue;
                    }
                }
                created++;
                if (!dryRun) {
                    Function f = createFunction(a, site.primary);
                    if (f == null || !f.getEntryPoint().equals(a)) {
                        failed.add(where + ": createFunction failed");
                        continue;
                    }
                }
                createdHere.add(site.addr);
            }
            labelled.add(site);
        }

        // Pass 2: names, labels, tags, plate comments.
        for (Site site : labelled) {
            monitor.checkCancelled();
            Address a = toAddr(site.addr);
            String where = String.format("0x%08X %s", site.addr, site.primary);

            // Labels that OVERRIDES says are wrong here, that repeat the function name, or that an analyzer derived:
            // the EE extension's syscall analyzer names stubs by syscall number only, so where two stubs share a
            // number (0x10 AddIntcHandler/AddIntcHandler2, 0x12 AddDmacHandler/AddDmacHandler2) it gives both stubs
            // both names. The scanner names replace them.
            for (Symbol s : currentProgram.getSymbolTable().getSymbols(a)) {
                if (s.getSymbolType() == SymbolType.LABEL &&
                    (site.dropped.contains(s.getName()) || s.getName().equals(site.primary) ||
                        (s.getSource() == SourceType.ANALYSIS && !site.finalNames.containsValue(s.getName())))) {
                    removedLabels.add(where + ": removed label " + s.getName() + " (" + s.getSource() + ")");
                    if (!dryRun) {
                        s.delete();
                    }
                }
            }

            Function f = getFunctionAt(a);
            if (f != null) {
                SourceType oldSource = f.getSymbol().getSource();
                if (f.getName().equals(site.primary)) {
                    if (!createdHere.contains(site.addr)) {
                        unchanged++;
                    }
                    // Same name from an analyzer: make it USER_DEFINED so re-analysis cannot replace it.
                    if (oldSource != SourceType.USER_DEFINED) {
                        sourceUpgraded++;
                        if (!dryRun) {
                            f.getSymbol().setSource(SourceType.USER_DEFINED); // setName ignores an unchanged name
                        }
                    }
                }
                else {
                    String old = f.getName();
                    boolean oldIsDefault = oldSource == SourceType.DEFAULT;
                    if (!dryRun) {
                        f.setName(site.primary, SourceType.USER_DEFINED);
                    }
                    renamed++;
                    if (oldIsDefault && !old.equalsIgnoreCase(String.format("FUN_%08x", site.addr))) {
                        renamedNonDefault.add(where + " (was " + old + ", " + oldSource +
                            (f.isThunk() ? ", thunk of " + f.getThunkedFunction(false).getEntryPoint() : "") + ")");
                    }
                    if (!oldIsDefault) {
                        renamedNonDefault.add(where + " (was " + old + ", " + oldSource + ")");
                        // Keep a name someone gave by hand or that came from symbols; scanner names (also unsuffixed
                        // duplicates) are covered by the labels below, and analyzer names are replaced (see above).
                        if (oldSource != SourceType.ANALYSIS && !site.finalNames.containsKey(old) &&
                            !site.finalNames.containsValue(old) && !site.dropped.contains(old)) {
                            keptNames.add(where + ": kept old name " + old + " as a label");
                            if (!dryRun) {
                                createLabel(a, old, false, SourceType.USER_DEFINED);
                            }
                        }
                    }
                }
            }

            if (f != null && f.isThunk()) {
                thunks.add(where);
            }
            Symbol[] symbols = currentProgram.getSymbolTable().getSymbols(a);
            for (String name : site.secondary) {
                if (!hasSymbolNamed(symbols, name)) {
                    labels++;
                    if (!dryRun) {
                        createLabel(a, name, false, SourceType.USER_DEFINED);
                    }
                }
            }

            Set<String> wantTags = new LinkedHashSet<>();
            site.libs.forEach(lib -> wantTags.add("SCE_" + lib));
            if (SUSPECTS.containsKey(site.addr)) {
                wantTags.add(SUSPECT_TAG);
            }
            Set<String> haveTags = new HashSet<>();
            if (f != null) {
                for (FunctionTag tag : f.getTags()) {
                    haveTags.add(tag.getName());
                }
            }
            for (String tag : wantTags) {
                if (!haveTags.contains(tag)) {
                    tags++;
                    if (!dryRun) {
                        f.addTag(tag);
                    }
                }
            }

            String plate = plateComment(site);
            String existing = getPlateComment(a);
            if (!plate.equals(existing)) {
                if (existing == null || existing.isBlank() || existing.startsWith(COMMENT_MARKER)) {
                    comments++;
                    if (!dryRun) {
                        setPlateComment(a, plate);
                    }
                }
                else {
                    foreignComments.add(where + ": kept existing plate comment");
                }
            }
        }

        // Sizes, after all splits. In a dry run this shows the current state.
        List<String> sizeReport = new ArrayList<>();
        int sizeEqual = 0;
        for (Site site : labelled) {
            Function f = getFunctionAt(toAddr(site.addr));
            if (f == null) {
                continue;
            }
            AddressSetView body = f.getBody();
            long bodySize = body.getNumAddresses();
            long span = body.getMaxAddress().getOffset() + 1 - site.addr;
            if (bodySize == site.size() && span == site.size()) {
                sizeEqual++;
                continue;
            }
            boolean large = bodySize > 2L * site.size() + 32 || 2 * bodySize < site.size() || span > 2L * site.size() + 64;
            sizeReport.add(String.format("%s0x%08X %-32s csv=%d ghidra body=%d span=%d", large ? "LARGE " : "      ",
                site.addr, site.primary, site.size(), bodySize, span));
        }

        String mode = dryRun ? " [DRY RUN: nothing changed]" : "";
        println("LabelSceSymbols" + mode);
        println(String.format("  CSV %s: %d rows, %d addresses, %d unique names; %d runtime names from %s",
            csv.getPath(), rowCount[0], sites.size(), uniqueNames.size(), runtimeNames.size(), exporter.getName()));
        println(String.format("  functions: renamed %d, already named %d (analyzer name made USER_DEFINED %d), " +
            "created %d (disassembled first %d, split out of another function %d), skipped %d, failed %d", renamed,
            unchanged, sourceUpgraded, created, disassembled, splits.size(), skipped.size(), failed.size()));
        println(String.format("  labels removed %d, old names kept as labels %d", removedLabels.size(),
            keptNames.size()));
        println(String.format("  secondary labels added %d, tags added %d, plate comments set %d", labels, tags,
            comments));
        println(String.format("  sizes: %d match the CSV size, %d differ", sizeEqual, sizeReport.size()));
        printSection("Skipped", skipped);
        printSection("Failed", failed);
        printSection("Split out of an existing function", splits);
        printSection("Renamed from a name other than FUN_<address>", renamedNonDefault);
        printSection("Old names kept as labels", keptNames);
        printSection("Labels removed", removedLabels);
        printSection("Foreign plate comments left alone", foreignComments);
        printSection("Thunk functions (check by hand)", thunks);
        List<String> aliases = new ArrayList<>();
        for (Site site : sites) {
            boolean suffixed = site.finalNames.entrySet().stream().anyMatch(e -> !e.getKey().equals(e.getValue()));
            if (site.names.size() + site.dropped.size() > 1 || suffixed) {
                aliases.add(String.format("0x%08X %s  labels=%s%s%s", site.addr, site.primary, site.secondary,
                    site.dropped.isEmpty() ? "" : "  dropped=" + site.dropped,
                    SUSPECTS.containsKey(site.addr) ? "  SUSPECT" : ""));
            }
        }
        printSection("Addresses with several names or suffixed duplicates", aliases);
        List<String> suspects = new ArrayList<>();
        SUSPECTS.forEach((addr, why) -> suspects.add(String.format("0x%08X: %s", addr, why)));
        printSection("Suspect hits (tag " + SUSPECT_TAG + ")", suspects);
        printSection("Size differences (CSV size vs Ghidra body)", sizeReport);
    }

    private void printSection(String title, List<String> lines) {
        if (lines.isEmpty()) {
            return;
        }
        println(title + " (" + lines.size() + "):");
        for (String line : lines) {
            println("  " + line);
        }
    }
}
