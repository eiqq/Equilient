import io.netty.buffer.ByteBuf;
import io.netty.buffer.Unpooled;
import java.io.BufferedInputStream;
import java.io.DataInputStream;
import java.io.EOFException;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.List;
import java.util.Map;
import java.util.TreeMap;
import net.minecraft.SharedConstants;
import net.minecraft.client.multiplayer.ClientRegistryLayer;
import net.minecraft.client.multiplayer.KnownPacksManager;
import net.minecraft.client.multiplayer.RegistryDataCollector;
import net.minecraft.core.RegistryAccess;
import net.minecraft.network.RegistryFriendlyByteBuf;
import net.minecraft.network.VarInt;
import net.minecraft.network.codec.StreamCodec;
import net.minecraft.network.protocol.Packet;
import net.minecraft.network.protocol.common.ClientboundUpdateTagsPacket;
import net.minecraft.network.protocol.configuration.ClientboundFinishConfigurationPacket;
import net.minecraft.network.protocol.configuration.ClientboundRegistryDataPacket;
import net.minecraft.network.protocol.configuration.ClientboundSelectKnownPacks;
import net.minecraft.network.protocol.configuration.ConfigurationProtocols;
import net.minecraft.network.protocol.game.GameProtocols;
import net.minecraft.network.protocol.login.LoginProtocols;
import net.minecraft.server.Bootstrap;

/**
 * C++ 클라이언트가 받아 적은 패킷(capture)을 진짜 바닐라 코덱으로 풀어 본다.
 * 못 풀거나 남는 바이트가 있으면 C++ 통신 층(자르기, 압축, 상태 전환)이 틀린 것이다.  사용: Decode build/capture.bin
 */
public class Decode {
    @SuppressWarnings({"unchecked", "rawtypes"})
    public static void main(String[] args) throws Exception {
        SharedConstants.tryDetectVersion();
        Bootstrap.bootStrap();
        KnownPacksManager known = new KnownPacksManager();
        RegistryDataCollector registries = new RegistryDataCollector();
        StreamCodec play = null;
        Map<String, Integer> good = new TreeMap<>(), bad = new TreeMap<>();
        try (DataInputStream in = new DataInputStream(new BufferedInputStream(Files.newInputStream(Path.of(args[0]))))) {
            while (true) {
                int state;
                try {
                    state = in.readUnsignedByte();
                } catch (EOFException e) {
                    break;
                }
                int id = in.readInt();
                if (state == 3) { in.readNBytes(in.readInt()); continue; }  // 틱이 흘렀다는 표시
                ByteBuf buf = Unpooled.buffer();
                VarInt.write(buf, id);
                buf.writeBytes(in.readNBytes(in.readInt()));
                String key = state + "/" + id;
                try {
                    StreamCodec codec = state == 0 ? LoginProtocols.CLIENTBOUND.codec() : state == 1 ? ConfigurationProtocols.CLIENTBOUND.codec() : play;
                    Packet<?> packet = (Packet<?>)codec.decode(buf);
                    key = List.of("login", "configuration", "play").get(state) + "/" + packet.type().id().getPath();
                    if (buf.isReadable()) throw new IllegalStateException("남은 바이트 " + buf.readableBytes());
                    good.merge(key, 1, Integer::sum);
                    if (packet instanceof ClientboundSelectKnownPacks p) known.trySelectingPacks(p.knownPacks());
                    if (packet instanceof ClientboundRegistryDataPacket p) registries.appendContents(p.registry(), p.entries());
                    if (state == 1 && packet instanceof ClientboundUpdateTagsPacket p) registries.appendTags(p.tags());
                    if (packet instanceof ClientboundFinishConfigurationPacket) {
                        RegistryAccess.Frozen all;
                        try (var data = known.createResourceManager()) {
                            all = registries.collectGameRegistries(data, ClientRegistryLayer.createRegistryAccess().compositeAccess(), false);
                        }
                        play = GameProtocols.CLIENTBOUND_TEMPLATE.bind(RegistryFriendlyByteBuf.decorator(all)).codec();
                        registries = new RegistryDataCollector();
                    }
                } catch (Exception e) {
                    if (bad.merge(key, 1, Integer::sum) == 1) System.out.println("못 풂 " + key + ": " + e);
                }
            }
        }
        System.out.println("풀린 것 " + good.values().stream().mapToInt(i -> i).sum() + "개 " + good);
        int failed = bad.values().stream().mapToInt(i -> i).sum();
        System.out.println((failed == 0 && !good.isEmpty() ? "통과" : "실패") + ": 못 푼 것 " + failed + "개 " + bad);
        System.exit(failed == 0 && !good.isEmpty() ? 0 : 1);
    }
}
