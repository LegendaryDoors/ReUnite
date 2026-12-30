// ReUnite: deletes the functions that start at a list of addresses: function starts that are not starts, such as a
// switch's case labels (tools/find_missing_starts.py --case-label-starts lists them). Script argument 0: a text file
// with one address per line (0x-prefixed hex, anything after whitespace ignored, '#' lines skipped). The code stays
// disassembled; the function map then gives it to the function before it.
// Run with tools\ghidra\Run-GhidraHeadless.ps1 -Step unfunctions -List <file>; then -Step export.
//@category ReUnite
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;

import java.io.BufferedReader;
import java.io.FileReader;
import java.util.ArrayList;
import java.util.List;

public class DeleteFunctionsAt extends GhidraScript {
    @Override
    protected void run() throws Exception {
        String[] args = getScriptArgs();
        if (args.length < 1) {
            printerr("DeleteFunctionsAt: pass the address list file as the script argument");
            return;
        }
        List<Address> wanted = new ArrayList<>();
        try (BufferedReader reader = new BufferedReader(new FileReader(args[0]))) {
            String line;
            while ((line = reader.readLine()) != null) {
                line = line.trim();
                if (line.isEmpty() || line.startsWith("#")) continue;
                String token = line.split("\\s+")[0];
                if (token.startsWith("0x") || token.startsWith("0X")) token = token.substring(2);
                wanted.add(toAddr(Long.parseLong(token, 16)));
            }
        }
        int deleted = 0, absent = 0, failed = 0;
        for (Address address : wanted) {
            if (monitor.isCancelled()) break;
            Function function = getFunctionAt(address);
            if (function == null) { ++absent; continue; }
            if (currentProgram.getFunctionManager().removeFunction(address)) {
                ++deleted;
            } else {
                ++failed;
                println(String.format("DeleteFunctionsAt: failed at %s", address));
            }
        }
        println(String.format("REPORT: DeleteFunctionsAt: %d requested, %d deleted, %d not functions, %d failed",
            wanted.size(), deleted, absent, failed));
    }
}
