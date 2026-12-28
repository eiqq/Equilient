import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.List;
import java.util.stream.Collectors;
import net.minecraft.SharedConstants;
import net.minecraft.core.Registry;
import net.minecraft.core.registries.BuiltInRegistries;
import net.minecraft.server.Bootstrap;
import net.minecraft.world.level.block.Block;
import net.minecraft.world.level.block.state.BlockState;

/** 통신 번호표: data/registries.tsv (레지스트리, 번호, 이름), data/block_states.tsv (번호, 블록, 속성=값,...). 사용: Registries data */
public class Registries {
    public static void main(String[] args) throws Exception {
        SharedConstants.tryDetectVersion();
        Bootstrap.bootStrap();
        Path dir = Files.createDirectories(Path.of(args[0]));
        List<String> out = new ArrayList<>();
        for (Registry<?> r : BuiltInRegistries.REGISTRY) dump(r, out);
        Files.write(dir.resolve("registries.tsv"), out);
        List<String> states = new ArrayList<>();
        for (BlockState s : Block.BLOCK_STATE_REGISTRY) {
            if (Block.getId(s) != states.size()) throw new IllegalStateException("번호가 이어지지 않음");
            states.add(states.size() + "\t" + BuiltInRegistries.BLOCK.getKey(s.getBlock()) + "\t"
                + s.getProperties().stream().map(p -> p.getName() + "=" + name(s, p)).collect(Collectors.joining(",")));
        }
        Files.write(dir.resolve("block_states.tsv"), states);
        System.out.println("레지스트리 " + BuiltInRegistries.REGISTRY.size() + "개 " + out.size() + "줄, 블록 상태 " + states.size() + "개");
        System.exit(0);
    }

    private static <T> void dump(Registry<T> r, List<String> out) {
        for (T v : r) out.add(r.key().identifier() + "\t" + r.getId(v) + "\t" + r.getKey(v));
    }

    private static <T extends Comparable<T>> String name(BlockState s, net.minecraft.world.level.block.state.properties.Property<T> p) {
        return p.getName(s.getValue(p));
    }
}
