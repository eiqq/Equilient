import io.netty.buffer.ByteBuf;
import io.netty.buffer.Unpooled;
import java.io.DataOutputStream;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Optional;
import java.util.Set;
import net.minecraft.SharedConstants;
import net.minecraft.core.Registry;
import net.minecraft.core.registries.Registries;
import net.minecraft.network.RegistryFriendlyByteBuf;
import net.minecraft.network.VarInt;
import net.minecraft.network.codec.StreamCodec;
import net.minecraft.network.protocol.Packet;
import net.minecraft.network.protocol.configuration.ClientboundFinishConfigurationPacket;
import net.minecraft.network.protocol.configuration.ConfigurationProtocols;
import net.minecraft.network.protocol.game.ClientboundLoginPacket;
import net.minecraft.network.protocol.game.CommonPlayerSpawnInfo;
import net.minecraft.network.protocol.game.GameProtocols;
import net.minecraft.resources.RegistryDataLoader;
import net.minecraft.server.Bootstrap;
import net.minecraft.server.RegistryLayer;
import net.minecraft.server.network.config.SynchronizeRegistriesTask;
import net.minecraft.server.packs.PackType;
import net.minecraft.server.packs.repository.KnownPack;
import net.minecraft.server.packs.repository.ServerPacksSource;
import net.minecraft.server.packs.resources.MultiPackResourceManager;
import net.minecraft.tags.TagLoader;
import net.minecraft.world.level.GameType;
import net.minecraft.world.level.Level;
import net.minecraft.world.level.dimension.BuiltinDimensionTypes;

/**
 * 26.4 서버에서 받아 적은 캡처가 없으므로, 접속 단계와 로그인 패킷을 바닐라 서버의 코드(WorldLoader, SynchronizeRegistriesTask)로 만들어 캡처와 같은 모양으로 적는다.
 *   Capture build/capture.bin
 * 든 것은 select_known_packs, registry_data, update_tags, finish_configuration, login 뿐이다. 놀이 중의 패킷은 Entities 의 표본과 World synth 가 맡는다.
 */
@SuppressWarnings({"unchecked", "rawtypes"})
public class Capture {
    static DataOutputStream out;
    static int count;

    static void write(int state, StreamCodec codec, Packet<?> packet) {
        ByteBuf buf = Unpooled.buffer();
        codec.encode(buf, packet);
        try {
            out.writeByte(state);
            out.writeInt(VarInt.read(buf));
            out.writeInt(buf.readableBytes());
            buf.readBytes(out, buf.readableBytes());
        } catch (java.io.IOException e) { throw new java.io.UncheckedIOException(e); }
        count++;
    }

    public static void main(String[] args) throws Exception {
        SharedConstants.tryDetectVersion();
        Bootstrap.bootStrap();
        var packs = ServerPacksSource.createVanillaTrustedRepository();
        packs.reload();
        packs.setSelected(List.of("vanilla"));
        out = new DataOutputStream(new java.io.BufferedOutputStream(Files.newOutputStream(Path.of(args[0]))));
        try (var close = out; var resources = new MultiPackResourceManager(PackType.SERVER_DATA, packs.openAllSelected())) {
            // WorldLoader.load 가 레지스트리를 만드는 줄
            var layers = RegistryLayer.createRegistryAccess();
            var tags = TagLoader.loadTagsForExistingRegistries(resources, layers.getLayer(RegistryLayer.STATIC));
            var context = TagLoader.buildUpdatedLookups(layers.getAccessForLoading(RegistryLayer.WORLD), tags);
            layers = layers.replaceFrom(RegistryLayer.WORLD, RegistryDataLoader.load(resources, context, RegistryDataLoader.WORLD_REGISTRIES, Runnable::run).join());
            tags.forEach(Registry.PendingTags::apply);

            var known = List.of(KnownPack.vanilla("core"));
            var task = new SynchronizeRegistriesTask(known, layers);
            StreamCodec configuration = ConfigurationProtocols.CLIENTBOUND.codec();
            task.start(p -> write(1, configuration, p));
            task.handleResponse(known, p -> write(1, configuration, p));  // 바닐라 클라이언트는 같은 꾸러미를 안다고 답한다
            write(1, configuration, ClientboundFinishConfigurationPacket.INSTANCE);

            var access = layers.compositeAccess();
            var levels = new LinkedHashSet<>(List.of(Level.OVERWORLD, Level.END, Level.NETHER));
            var spawn = new CommonPlayerSpawnInfo(access.lookupOrThrow(Registries.DIMENSION_TYPE).getOrThrow(BuiltinDimensionTypes.OVERWORLD), Level.OVERWORLD, GameType.SURVIVAL, Optional.empty(), false, Optional.empty(), 0, 63);
            write(2, GameProtocols.CLIENTBOUND_TEMPLATE.bind(RegistryFriendlyByteBuf.decorator(access)).codec(), new ClientboundLoginPacket(5, false, (Set)levels, 8, 8, 5, false, true, false, spawn, false, false));
        }
        System.out.println("접속 단계 패킷 " + count + "개, " + Files.size(Path.of(args[0])) / 1024 + "KB");
        System.exit(0);
    }
}
