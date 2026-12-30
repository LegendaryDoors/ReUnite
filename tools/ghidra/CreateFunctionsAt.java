// ReUnite: creates functions at a list of addresses the function map lacks (code reached only through function
// pointers: stranded blocks after a return, vtable targets). Script argument 0: a text file with one address per
// line (0x-prefixed hex, anything after whitespace ignored, '#' lines skipped). An address inside an existing
// function's body splits that function (CreateFunctionCmd re-derives both bodies); existing starts are left alone.
// Run with tools\ghidra\Run-GhidraHeadless.ps1 -Step functions -List <file>; then -Step export.
//@category ReUnite
import ghidra.app.cmd.function.CreateFunctionCmd;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;
import ghidra.program.model.listing.Instruction;

import java.io.BufferedReader;
import java.io.FileReader;
import java.util.ArrayList;
import java.util.List;

public class CreateFunctionsAt extends GhidraScript {
    @Override
    protected void run() throws Exception {
        String[] args = getScriptArgs();
        if (args.length < 1) {
            printerr("CreateFunctionsAt: pass the address list file as the script argument");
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
        int created = 0, existing = 0, disassembled = 0, failed = 0;
        for (Address address : wanted) {
            if (monitor.isCancelled()) break;
            Function present = getFunctionAt(address);
            if (present != null) { ++existing; continue; }
            Instruction instruction = getInstructionAt(address);
            if (instruction == null) {
                // Code Ghidra never disassembled (it saw it as unreachable): disassemble from here first.
                disassemble(address);
                ++disassembled;
            }
            CreateFunctionCmd cmd = new CreateFunctionCmd(address);
            if (cmd.applyTo(currentProgram, monitor) && getFunctionAt(address) != null) {
                ++created;
            } else {
                ++failed;
                println(String.format("CreateFunctionsAt: failed at %s: %s", address, cmd.getStatusMsg()));
            }
        }
        println(String.format("REPORT: CreateFunctionsAt: %d requested, %d created (%d needed disassembly), %d already functions, %d failed",
            wanted.size(), created, disassembled, existing, failed));
    }
}
