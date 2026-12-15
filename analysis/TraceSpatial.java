// Inspect the THX Spatial class and trace its processing and initialization paths.
// @category Audio

import java.io.Writer;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.HashSet;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.Set;

import com.google.gson.Gson;
import com.google.gson.GsonBuilder;
import ghidra.app.decompiler.DecompInterface;
import ghidra.app.decompiler.DecompileResults;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;
import ghidra.program.model.listing.Instruction;
import ghidra.program.model.listing.InstructionIterator;
import ghidra.program.model.symbol.FlowType;
import ghidra.program.model.symbol.Reference;
import ghidra.program.model.symbol.Symbol;

public class TraceSpatial extends GhidraScript {
    private static final int SUBTREE_LIMIT = 3500;
    private static final int DECOMPILE_DEPTH = 2;
    private final Gson json = new GsonBuilder().setPrettyPrinting().create();

    record Target(Function function, int depth) {}

    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        if (args.length < 2) {
            throw new IllegalArgumentException("usage: TraceSpatial.java <output-dir> <root-rva>...");
        }
        Path output = Path.of(args[0]);
        Path decompiled = output.resolve("local-decompiled");
        Files.createDirectories(decompiled);
        ArrayDeque<Target> queue = new ArrayDeque<>();
        Set<Address> scheduled = new HashSet<>();
        List<String> roots = new ArrayList<>();
        for (int i = 1; i < args.length; i++) {
            long offset = Long.parseUnsignedLong(args[i].replaceFirst("^0x", ""), 16);
            Address address = currentProgram.getImageBase().add(offset);
            Function function = getFunctionAt(address);
            if (function == null) {
                throw new IllegalArgumentException("no function at RVA " + args[i]);
            }
            roots.add(location(address));
            if (scheduled.add(address)) {
                queue.add(new Target(function, 0));
            }
        }

        List<Map<String, Object>> nodes = new ArrayList<>();
        DecompInterface decompiler = new DecompInterface();
        decompiler.openProgram(currentProgram);
        try {
            while (!queue.isEmpty() && nodes.size() < SUBTREE_LIMIT) {
                monitor.checkCancelled();
                Target target = queue.removeFirst();
                Function function = target.function();
                String entry = location(function.getEntryPoint());
                List<Map<String, Object>> edges = trace(function, target.depth(), queue, scheduled);
                Map<String, Object> node = new LinkedHashMap<>();
                node.put("entry", entry);
                node.put("name", function.getName(true));
                node.put("depth", target.depth());
                node.put("body_bytes", function.getBody().getNumAddresses());
                node.put("listing_signature", function.getSignature().getPrototypeString());
                node.put("edges", edges);
                if (target.depth() <= DECOMPILE_DEPTH) {
                    DecompileResults result = decompiler.decompileFunction(function, 12, monitor);
                    if (result.decompileCompleted() && result.getDecompiledFunction() != null) {
                        node.put("decompiler_signature", result.getDecompiledFunction().getSignature());
                        node.put("references", incomingReferences(function));
                        Files.writeString(decompiled.resolve(entry + ".c"),
                            result.getDecompiledFunction().getC());
                    } else {
                        node.put("decompilation_error", result.getErrorMessage());
                    }
                }
                nodes.add(node);
            }
        } finally {
            decompiler.dispose();
        }

        Map<String, Object> report = new LinkedHashMap<>();
        report.put("program", currentProgram.getName());
        report.put("image_base", currentProgram.getImageBase().toString());
        report.put("language", currentProgram.getLanguageID().toString());
        report.put("roots", roots);
        report.put("nodes", nodes);
        report.put("unvisited", queue.stream().map(t -> location(t.function().getEntryPoint())).toList());
        try (Writer writer = Files.newBufferedWriter(output.resolve("call-graph.json"))) {
            json.toJson(report, writer);
        }
        println("Traced " + nodes.size() + " functions, " + queue.size() + " unvisited.");
    }

    private List<Map<String, Object>> trace(Function function, int depth, ArrayDeque<Target> queue,
            Set<Address> scheduled) throws Exception {
        List<Map<String, Object>> edges = new ArrayList<>();
        InstructionIterator instructions = currentProgram.getListing().getInstructions(function.getBody(), true);
        while (instructions.hasNext()) {
            monitor.checkCancelled();
            Instruction instruction = instructions.next();
            FlowType flow = instruction.getFlowType();
            if ((!flow.isCall() && !flow.isJump()) || instruction.getMnemonicString().startsWith("INT")) {
                continue;
            }
            Set<Address> destinations = new HashSet<>(List.of(instruction.getFlows()));
            for (Reference reference : instruction.getReferencesFrom()) {
                if (reference.getReferenceType().isFlow()) {
                    destinations.add(reference.getToAddress());
                } else if (flow.isComputed()) {
                    Address candidate = reference.getToAddress();
                    Symbol symbol = getSymbolAt(candidate);
                    if (candidate.isExternalAddress() || (symbol != null && symbol.isExternal())) {
                        destinations.add(candidate);
                    } else {
                        for (Reference derived : getReferencesFrom(candidate)) {
                            if (derived.isExternalReference()) {
                                destinations.add(derived.getToAddress());
                            }
                        }
                    }
                }
            }
            if (destinations.isEmpty()) {
                edges.add(edge(instruction, "unresolved", null, null));
                continue;
            }
            for (Address destination : destinations.stream().sorted().toList()) {
                if (!flow.isCall() && function.getBody().contains(destination)) {
                    continue;
                }
                Function callee = getFunctionAt(destination);
                if (callee != null && callee.isThunk()) {
                    callee = callee.getThunkedFunction(true);
                }
                if (callee != null) {
                    edges.add(edge(instruction, callee.isExternal() ? "external" : "function",
                        callee.getEntryPoint(), callee.getName(true)));
                    if (!callee.isExternal() && scheduled.add(callee.getEntryPoint())) {
                        queue.addLast(new Target(callee, depth + 1));
                    }
                } else {
                    Symbol symbol = getSymbolAt(destination);
                    edges.add(edge(instruction, destination.isExternalAddress() ? "external" : "unresolved",
                        destination, symbol == null ? null : symbol.getName(true)));
                }
            }
        }
        return edges;
    }

    private List<Map<String, String>> incomingReferences(Function function) {
        List<Map<String, String>> references = new ArrayList<>();
        for (Reference reference : getReferencesTo(function.getEntryPoint())) {
            Map<String, String> entry = new LinkedHashMap<>();
            Address from = reference.getFromAddress();
            entry.put("from", location(from));
            entry.put("type", reference.getReferenceType().toString());
            Function caller = from.isMemoryAddress() ? getFunctionContaining(from) : null;
            if (caller != null) {
                entry.put("function", location(caller.getEntryPoint()));
            }
            references.add(entry);
        }
        return references;
    }

    private Map<String, Object> edge(Instruction instruction, String kind, Address to, String name) {
        Map<String, Object> edge = new LinkedHashMap<>();
        edge.put("site", location(instruction.getAddress()));
        edge.put("operation", instruction.getMnemonicString());
        edge.put("kind", kind);
        if (to != null) {
            edge.put("to", location(to));
        }
        if (name != null) {
            edge.put("name", name);
        }
        return edge;
    }

    private String location(Address address) {
        if (!address.getAddressSpace().equals(currentProgram.getImageBase().getAddressSpace())) {
            return address.toString();
        }
        return "0x" + Long.toHexString(address.subtract(currentProgram.getImageBase()));
    }
}
