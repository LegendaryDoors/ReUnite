// Writes two files next to the raw ExportPS2Functions.java export:
//   entries=<path>  every Ghidra function (Start,End,Size,Block,Name; End = highest body address + 1, Size = body
//                   bytes, as ExportPS2Functions writes them). tools/ghidra_functions.py keeps only raw-export rows
//                   that start at one of these entry points: the raw CSV also lists code labels, and the FUN_ prefix
//                   no longer identifies functions once LabelSceSymbols.java has named the SDK functions.
//                   Default: <ReUnite>/build/ghidra/ghidra_function_entries.csv
//   sdk=<path>      address,name,lib,status of every function tagged SCE_<lib> by LabelSceSymbols.java (SCE_suspect
//                   is a marker, not a lib). `status` is not in Ghidra: it is the verification state the SDK map
//                   carries (`verified` = proven by hash, call sites or a trace recorded in;
//                   `scanner` = sce-symbol-scanner's guess). The existing file's status is kept per address; a row
//                   that is new to the file gets `scanner`. Default: <ReUnite>/games/unite/recomp/unite_sdk.csv
// Paths may contain spaces: an argument that does not start a new option continues the previous one (the Ghidra
// MCP splits script arguments on whitespace).
//
// Part of ReUnite (GPL-3.0).
// @category ReUnite

import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.AddressSetView;
import ghidra.program.model.listing.Function;
import ghidra.program.model.listing.FunctionTag;
import ghidra.program.model.mem.MemoryBlock;

import java.io.File;
import java.io.PrintWriter;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.TreeSet;

public class ExportFunctionEntries extends GhidraScript {

    private Map<String, String> parseArgs() {
        Map<String, String> opts = new LinkedHashMap<>();
        String key = null;
        for (String arg : getScriptArgs()) {
            if (arg.startsWith("entries=") || arg.startsWith("sdk=")) {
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

    private static String csvField(String s) {
        return s.contains(",") || s.contains("\"") ? "\"" + s.replace("\"", "\"\"") + "\"" : s;
    }

    // The `status` column of the existing SDK map, by address. Rows without one (an older three-column file) count
    // as `scanner`.
    private static Map<Long, String> readExistingStatus(File sdk) throws Exception {
        Map<Long, String> status = new HashMap<>();
        if (!sdk.isFile()) {
            return status;
        }
        for (String line : Files.readAllLines(sdk.toPath(), StandardCharsets.UTF_8)) {
            String[] fields = line.replace("﻿", "").split(",", -1); // a BOM, if an editor added one
            if (fields.length < 2 || !fields[0].startsWith("0x")) {
                continue;
            }
            try {
                String value = fields.length >= 4 ? fields[3].trim() : "";
                status.put(Long.parseLong(fields[0].substring(2), 16), value.isEmpty() ? "scanner" : value);
            }
            catch (NumberFormatException ignored) {
                // not an address row
            }
        }
        return status;
    }

    @Override
    public void run() throws Exception {
        Map<String, String> opts = parseArgs();
        File root = new File(getSourceFile().getAbsolutePath()).getParentFile().getParentFile().getParentFile();
        File entries = new File(opts.getOrDefault("entries",
            new File(root, "build/ghidra/ghidra_function_entries.csv").getPath()));
        File sdk = new File(opts.getOrDefault("sdk", new File(root, "games/unite/recomp/unite_sdk.csv").getPath()));
        entries.getAbsoluteFile().getParentFile().mkdirs();
        sdk.getAbsoluteFile().getParentFile().mkdirs();

        Map<Long, String> existingStatus = readExistingStatus(sdk);
        int functions = 0, empty = 0, kept = 0;
        List<String> sdkRows = new ArrayList<>();
        try (PrintWriter w = new PrintWriter(entries, StandardCharsets.UTF_8)) {
            w.println("Start,End,Size,Block,Name");
            for (Function f : currentProgram.getFunctionManager().getFunctions(true)) {
                monitor.checkCancelled();
                AddressSetView body = f.getBody();
                long start = f.getEntryPoint().getOffset();
                if (body == null || body.isEmpty()) {
                    empty++;
                    continue;
                }
                MemoryBlock block = getMemoryBlock(f.getEntryPoint());
                w.printf("0x%08X,0x%08X,%d,%s,%s%n", start, body.getMaxAddress().getOffset() + 1,
                    body.getNumAddresses(), block == null ? "" : block.getName(), csvField(f.getName()));
                functions++;

                TreeSet<String> libs = new TreeSet<>();
                for (FunctionTag tag : f.getTags()) {
                    if (tag.getName().startsWith("SCE_") && !tag.getName().equals("SCE_suspect")) {
                        libs.add(tag.getName().substring(4));
                    }
                }
                if (!libs.isEmpty()) {
                    String status = existingStatus.get(start);
                    if (status != null) {
                        kept++;
                    }
                    sdkRows.add(String.format("0x%08X,%s,%s,%s", start, csvField(f.getName()), String.join("/", libs),
                        status == null ? "scanner" : status));
                }
            }
        }
        try (PrintWriter w = new PrintWriter(sdk, StandardCharsets.UTF_8)) {
            w.println("address,name,lib,status");
            sdkRows.forEach(w::println);
        }
        println(String.format("ExportFunctionEntries: %d functions (%d with an empty body skipped) -> %s", functions,
            empty, entries.getPath()));
        println(String.format("ExportFunctionEntries: %d SDK functions -> %s (%d kept their status, %d new rows marked scanner)",
            sdkRows.size(), sdk.getPath(), kept, sdkRows.size() - kept));
    }
}
