// Ludoris export script: writes a bounded JSON summary (sections plus functions that reference watched external APIs).
// It never writes decompiled text, strings from the program, or the program's path.
// Arguments: <watchFile> <outFile> <maxFunctionsPerApi>; the watch file has lines "<category>\t<apiName>".
import ghidra.app.script.GhidraScript;
import ghidra.framework.Application;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;
import ghidra.program.model.listing.FunctionManager;
import ghidra.program.model.listing.Program;
import ghidra.program.model.mem.MemoryBlock;
import ghidra.program.model.symbol.Reference;
import ghidra.program.model.symbol.ReferenceManager;
import ghidra.program.model.symbol.SourceType;
import ghidra.program.model.symbol.Symbol;
import ghidra.program.model.symbol.SymbolIterator;
import ghidra.program.model.symbol.SymbolTable;
import ghidra.program.util.GhidraProgramUtilities;

import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Paths;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

public class LudorisExport extends GhidraScript {

    private static String q(String s) {
        if (s == null) return "null";
        StringBuilder b = new StringBuilder("\"");
        for (int i = 0; i < s.length(); i++) {
            char c = s.charAt(i);
            switch (c) {
                case '"': b.append("\\\""); break;
                case '\\': b.append("\\\\"); break;
                case '\n': b.append("\\n"); break;
                case '\r': b.append("\\r"); break;
                case '\t': b.append("\\t"); break;
                default:
                    if (c < 0x20 || c > 0x7e) b.append(String.format("\\u%04x", (int) c)); else b.append(c);
            }
        }
        return b.append('"').toString();
    }

    @Override
    protected void run() throws Exception {
        String[] args = getScriptArgs();
        if (args.length < 3) throw new IllegalArgumentException("expected <watchFile> <outFile> <maxFunctionsPerApi>");
        final int maxFn = Math.max(1, Math.min(100, Integer.parseInt(args[2])));
        List<String[]> watch = new ArrayList<>();
        for (String line : Files.readAllLines(Paths.get(args[0]), StandardCharsets.UTF_8)) {
            line = line.trim();
            if (line.isEmpty()) continue;
            int t = line.indexOf('\t');
            if (t > 0) watch.add(new String[] {line.substring(0, t), line.substring(t + 1)});
        }

        final Program p = currentProgram;
        final long base = p.getImageBase().getOffset();
        final FunctionManager fm = p.getFunctionManager();
        final ReferenceManager rm = p.getReferenceManager();
        final SymbolTable st = p.getSymbolTable();

        StringBuilder sb = new StringBuilder();
        sb.append("{\"schema\":\"ludoris.deep_export/1.0\"");
        sb.append(",\"ghidraVersion\":").append(q(Application.getApplicationVersion()));
        sb.append(",\"imageBase\":").append(base);
        sb.append(",\"analyzed\":").append(GhidraProgramUtilities.isAnalyzed(p));
        sb.append(",\"functionCount\":").append(fm.getFunctionCount());

        sb.append(",\"sections\":[");
        boolean first = true;
        int blocks = 0;
        for (MemoryBlock b : p.getMemory().getBlocks()) {
            // Only blocks that belong to the loaded image (Ghidra also adds synthetic ones such as the thread data block).
            long rel = b.getStart().getOffset() - base;
            if (b.getStart().getAddressSpace().isExternalSpace() || rel < 0 || rel > 0xFFFFFFFFL) continue;
            if (++blocks > 96) break;
            if (!first) sb.append(',');
            first = false;
            sb.append("{\"name\":").append(q(b.getName()))
              .append(",\"rva\":").append(b.getStart().getOffset() - base)
              .append(",\"size\":").append(b.getSize())
              .append(",\"executable\":").append(b.isExecute()).append('}');
        }
        sb.append(']');

        sb.append(",\"apis\":[");
        boolean firstApi = true;
        for (String[] w : watch) {
            monitor.checkCancelled();
            Map<Long, Integer> counts = new HashMap<>();
            int totalXrefs = 0;
            SymbolIterator it = st.getSymbols(w[1]);
            while (it.hasNext()) {
                Symbol s = it.next();
                if (!s.isExternal()) continue;
                for (Reference r : s.getReferences(monitor)) {
                    Function f = fm.getFunctionContaining(r.getFromAddress());
                    if (f != null && f.isThunk()) {
                        for (Reference c : rm.getReferencesTo(f.getEntryPoint())) {
                            Function caller = fm.getFunctionContaining(c.getFromAddress());
                            if (caller != null) {
                                counts.merge(caller.getEntryPoint().getOffset(), 1, Integer::sum);
                                totalXrefs++;
                            }
                        }
                    } else if (f != null) {
                        counts.merge(f.getEntryPoint().getOffset(), 1, Integer::sum);
                        totalXrefs++;
                    }
                }
            }
            if (counts.isEmpty()) continue;
            List<Map.Entry<Long, Integer>> sorted = new ArrayList<>(counts.entrySet());
            sorted.sort((a, b) -> b.getValue() != a.getValue().intValue() ? b.getValue() - a.getValue() : Long.compare(a.getKey(), b.getKey()));
            if (!firstApi) sb.append(',');
            firstApi = false;
            sb.append("{\"category\":").append(q(w[0])).append(",\"name\":").append(q(w[1]))
              .append(",\"functionCount\":").append(counts.size())
              .append(",\"xrefCount\":").append(totalXrefs)
              .append(",\"functions\":[");
            boolean firstFn = true;
            for (int i = 0; i < sorted.size() && i < maxFn; i++) {
                long off = sorted.get(i).getKey();
                Address a = p.getAddressFactory().getDefaultAddressSpace().getAddress(off);
                Function f = fm.getFunctionAt(a);
                String name = null;
                if (f != null && f.getSymbol() != null && f.getSymbol().getSource() != SourceType.DEFAULT) name = f.getName();
                if (!firstFn) sb.append(',');
                firstFn = false;
                sb.append("{\"entryRva\":").append(off - base).append(",\"name\":").append(q(name))
                  .append(",\"xrefCount\":").append(sorted.get(i).getValue()).append('}');
            }
            sb.append("]}");
        }
        sb.append("]}");
        Files.write(Paths.get(args[1]), sb.toString().getBytes(StandardCharsets.UTF_8));
        println("ludoris-export: wrote " + args[1]);
    }
}
