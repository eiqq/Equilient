import com.google.gson.JsonObject;
import com.mojang.authlib.GameProfile;
import com.mojang.brigadier.CommandDispatcher;
import com.mojang.serialization.JsonOps;
import io.netty.buffer.ByteBufUtil;
import io.netty.buffer.Unpooled;
import java.io.ByteArrayOutputStream;
import java.nio.file.Files;
import java.nio.file.Path;
import java.security.KeyPair;
import java.security.KeyPairGenerator;
import java.time.Instant;
import java.util.*;
import net.minecraft.SharedConstants;
import net.minecraft.client.multiplayer.ClientPacketListener;
import net.minecraft.client.multiplayer.ClientSuggestionContext;
import net.minecraft.client.multiplayer.chat.ChatTrustLevel;
import net.minecraft.commands.CommandSourceStack;
import net.minecraft.commands.Commands;
import net.minecraft.commands.arguments.ArgumentSignatures;
import net.minecraft.core.MappedRegistry;
import net.minecraft.core.Registry;
import net.minecraft.core.RegistryAccess;
import net.minecraft.core.RegistrySynchronization;
import net.minecraft.core.registries.Registries;
import net.minecraft.commands.SuggestionBox;
import net.minecraft.commands.suggestions.SuggestionContext;
import net.minecraft.data.registries.VanillaRegistries;
import net.minecraft.nbt.NbtOps;
import net.minecraft.network.FriendlyByteBuf;
import net.minecraft.network.RegistryFriendlyByteBuf;
import net.minecraft.network.chat.*;
import net.minecraft.network.codec.StreamCodec;
import net.minecraft.network.protocol.configuration.ClientboundRegistryDataPacket;
import net.minecraft.network.protocol.game.*;
import net.minecraft.resources.Identifier;
import net.minecraft.server.Bootstrap;
import net.minecraft.util.crypto.SigningCryptoUtils;
import net.minecraft.util.SignatureValidator;
import net.minecraft.util.Signer;
import net.minecraft.world.entity.player.ProfileKeyPair;
import net.minecraft.world.entity.player.ProfilePublicKey;
import net.minecraft.world.level.GameType;

// dev/tools/oracle.sh Signing build/signing/oracle.bin [build/signing/cpp.bin]
// 첫 실행은 일회용 키와 패킷을 만들고, 두 번째는 서버의 디코더로 C++ 서명을 검사한다.
public class Signing {
    static final int COUNT = 192;
    static final String NAME = "Tester";
    static final Instant now = Instant.ofEpochMilli(System.currentTimeMillis());
    static final UUID sender = UUID.randomUUID();
    static final FriendlyByteBuf out = new FriendlyByteBuf(Unpooled.buffer());
    static RegistryAccess registries;
    static ChatType.Bound chat;
    static KeyPair service, profile;
    static LocalChatSession local;
    static SuggestionBox commands;
    static ClientSuggestionContext source;

    static <P> void packet(StreamCodec<? super RegistryFriendlyByteBuf, P> codec, P value) {
        var buf = new RegistryFriendlyByteBuf(Unpooled.buffer(), registries);
        try {
            codec.encode(buf, value);
            out.writeByteArray(ByteBufUtil.getBytes(buf));
        } finally { buf.release(); }
    }

    static ProfilePublicKey certificate(Instant expiry) throws Exception {
        var data = new ProfilePublicKey.Data(expiry, profile.getPublic(), new byte[0]);
        var payload = data.getClass().getDeclaredMethod("signedPayload", UUID.class);
        payload.setAccessible(true);
        var signature = Signer.from(service.getPrivate(), "SHA1withRSA").sign((byte[])payload.invoke(data, sender));
        var validator = SignatureValidator.from(service.getPublic(), "SHA1withRSA");
        return ProfilePublicKey.createValidated(validator, sender, new ProfilePublicKey.Data(expiry, data.key(), signature));
    }

    static void playerInfo(RemoteChatSession session) throws Exception {
        var packet = new ClientboundPlayerInfoUpdatePacket(EnumSet.allOf(ClientboundPlayerInfoUpdatePacket.Action.class), List.of());
        var entries = packet.getClass().getDeclaredField("entries");
        entries.setAccessible(true);
        entries.set(packet, List.of(new ClientboundPlayerInfoUpdatePacket.Entry(sender, new GameProfile(sender, NAME),
                true, 150, GameType.SURVIVAL, Component.literal(NAME), true, 256, session.asData())));
        packet(ClientboundPlayerInfoUpdatePacket.STREAM_CODEC, packet);
    }

    @SuppressWarnings("unchecked")
    static void header() throws Exception {
        var world = VanillaRegistries.createWorldLookup();
        var types = world.lookupOrThrow(Registries.CHAT_TYPE);
        var registry = new MappedRegistry<>(Registries.CHAT_TYPE, types.registryLifecycle());
        Registry.register(registry, ChatType.CHAT, types.getOrThrow(ChatType.CHAT).value());
        // 26.4 의 명령 나무 코덱은 인수 종류의 번호도 이 등록부에서 찾는다
        registries = new RegistryAccess.ImmutableRegistryAccess(java.util.stream.Stream.concat(net.minecraft.core.registries.BuiltInRegistries.REGISTRY.stream(), java.util.stream.Stream.of(registry)).toList()).freeze();
        chat = ChatType.bind(ChatType.CHAT, registries, Component.literal(NAME));
        var generator = KeyPairGenerator.getInstance("RSA");
        generator.initialize(4096);
        service = generator.generateKeyPair();
        generator.initialize(2048);
        profile = generator.generateKeyPair();
        var pair = new ProfileKeyPair(profile.getPrivate(), certificate(now.plusSeconds(86400)), now.plusSeconds(43200));
        local = LocalChatSession.create(pair);
        var data = pair.publicKey().data();
        var keys = new JsonObject();
        keys.addProperty("privateKey", SigningCryptoUtils.pemRsaPrivateKeyToString(pair.privateKey()));
        keys.addProperty("publicKey", SigningCryptoUtils.rsaPublicKeyToString(data.key()));
        var json = new JsonObject();
        json.add("keyPair", keys);
        json.addProperty("publicKeySignatureV2", Base64.getEncoder().encodeToString(data.keySignature()));
        json.addProperty("publicKeySignature", "AA==");
        json.addProperty("expiresAt", data.expiresAt().toString());
        json.addProperty("refreshedAfter", pair.refreshedAfter().toString());
        out.writeUUID(sender).writeUUID(local.sessionId());
        out.writeLong(now.toEpochMilli()).writeLong(data.expiresAt().toEpochMilli()).writeLong(pair.refreshedAfter().toEpochMilli());
        out.writeUtf(json.toString());
        out.writeUtf(ProfileKeyPair.CODEC.encodeStart(JsonOps.INSTANCE, pair).result().orElseThrow().toString());
        out.writeByteArray(service.getPublic().getEncoded());
        packet(ServerboundChatSessionUpdatePacket.STREAM_CODEC, new ServerboundChatSessionUpdatePacket(local.asRemote().asData()));
        // SuggestionBox.toPacket 은 플레이어가 쓸 수 있는 것만 보낸다. 여기서는 모든 권한을 가진 사람처럼 나무를 통째로 보낸다
        var server = Commands.createVanilla(Commands.CommandSelection.DEDICATED, Commands.createValidationContext()).suggestionBox();
        var field = SuggestionBox.class.getDeclaredField("COMMAND_NODE_INSPECTOR");
        field.setAccessible(true);
        var inspector = (ClientboundCommandsPacket.NodeInspector<SuggestionContext>)field.get(null);
        field = SuggestionBox.class.getSuperclass().getDeclaredField("dispatcher");
        field.setAccessible(true);
        var tree = new ClientboundCommandsPacket(((CommandDispatcher<SuggestionContext>)field.get(server)).getRoot(), inspector);
        packet(ClientboundCommandsPacket.STREAM_CODEC, tree);
        commands = SuggestionBox.fromPacket(tree);
        Stubs.fill();
        var connection = Fonts.blank(ClientPacketListener.class);
        Fonts.field(ClientPacketListener.class, "registryAccess").set(connection, registries);
        Fonts.field(ClientPacketListener.class, "enabledFeatures").set(connection, net.minecraft.world.flag.FeatureFlags.VANILLA_SET);
        source = new ClientSuggestionContext(connection, null, net.minecraft.server.permissions.PermissionSet.ALL_PERMISSIONS);
        if (commands.parse("execute as @s run say hi", source).signables().requiresSignature())
            throw new AssertionError("루트로 돌아간 명령에 서명함");
        playerInfo(local.asRemote());
        RegistrySynchronization.packRegistries(NbtOps.INSTANCE, registries, Set.of(), (key, entries) ->
                packet(ClientboundRegistryDataPacket.STREAM_CODEC, new ClientboundRegistryDataPacket(key, entries)));
    }

    static int trust(PlayerChatMessage message, boolean secureOnly) {
        if (message == null) return 255;
        var shown = secureOnly ? message.removeUnsignedContent() : message;
        return ChatTrustLevel.evaluate(message, chat.decorate(shown.decoratedContent()), now).ordinal();
    }

    static void incoming(int index, PlayerChatMessage message, MessageSignatureCache cache) {
        packet(ClientboundPlayerChatPacket.STREAM_CODEC, new ClientboundPlayerChatPacket(index, sender,
                message.link().index(), Optional.ofNullable(message.signature()), message.signedBody().pack(cache),
                Optional.ofNullable(message.unsignedContent()), message.filterMask(), chat));
        cache.push(message.signedBody(), message.signature());
    }

    static Component decorated(int i, String text) {
        return switch (i % 11) {
            case 1 -> Component.literal("바뀐 내용");
            case 2 -> Component.literal("[" + text + "]").withStyle(s -> s.withBold(true));
            case 3 -> Component.literal("글꼴 ").append(Component.literal(text)
                    .withStyle(s -> s.withFont(new FontDescription.Resource(Identifier.withDefaultNamespace("alt")))));
            default -> null;
        };
    }

    static FriendlyByteBuf chain() throws Exception {
        var encoder = local.createMessageEncoder(sender);
        var signatures = new FriendlyByteBuf(Unpooled.buffer());
        var seen = new LastSeenMessagesTracker(LastSeenMessages.LAST_SEEN_MESSAGES_MAX_LENGTH);
        var cache = MessageSignatureCache.createDefault();
        var validator = local.asRemote().createMessageValidator(ProfilePublicKey.EXPIRY_GRACE_PERIOD);
        var random = new Random(263);
        int commands = 0, deleted = 0;
        out.writeVarInt(COUNT);
        for (int i = 0; i < COUNT; ++i) {
            String content = i == 0 ? "가".repeat(254) + "🌱" : "테스트 #" + i + " café 🐈 @p";
            String command = switch (i % 16) {
                case 4 -> "say " + content;
                case 6 -> "msg Tester " + content;
                case 8 -> "tell @a " + content;
                case 10 -> "w @a " + content;
                case 12 -> "me " + content;
                case 14 -> "teammsg " + content;
                default -> "";
            };
            Instant time = now.minusMillis((COUNT - i) * 223L);
            long salt = i == 0 ? Long.MIN_VALUE : random.nextLong();
            var update = seen.generateAndApplyUpdate();
            var body = new SignedMessageBody(content, time, salt, update.lastSeen());
            var link = new SignedMessageLink(i, sender, local.sessionId());
            var payload = new ByteArrayOutputStream();
            PlayerChatMessage.updateSignature(payload::writeBytes, link, body);
            out.writeUtf(content).writeLong(time.toEpochMilli()).writeLong(salt);
            out.writeUtf(command);
            MessageSignature signature;
            if (command.isEmpty()) {
                signature = encoder.pack(body);
                out.writeUtf("").writeByteArray(payload.toByteArray());
                out.writeBytes(signature.bytes());
                packet(ServerboundChatPacket.STREAM_CODEC, new ServerboundChatPacket(content, time, salt, Optional.of(signature), update.update()));
            } else {
                ++commands;
                var args = Signing.commands.parse(command, source).signables();
                if (args.arguments().size() != 1 || !args.arguments().getFirst().value().equals(content))
                    throw new AssertionError("명령 인자 파싱 오류 " + command);
                var signed = ArgumentSignatures.signCommand(args, value -> encoder.pack(new SignedMessageBody(value, time, salt, update.lastSeen())));
                var arg = signed.entries().getFirst();
                signature = arg.signature();
                out.writeUtf(arg.name()).writeByteArray(payload.toByteArray());
                out.writeBytes(signature.bytes());
                packet(ServerboundChatCommandSignedPacket.STREAM_CODEC, new ServerboundChatCommandSignedPacket(command, time, salt, signed, update.update()));
            }
            var mask = i > 24 && i % 9 == 0 ? FilterMask.FULLY_FILTERED : FilterMask.PASS_THROUGH;
            if (i % 13 == 5) {
                mask = new FilterMask(content.length());
                mask.setFiltered(1);
            }
            var message = new PlayerChatMessage(link, signature, body, decorated(i, content), mask);
            if (validator.updateAndValidate(message) == null) throw new AssertionError("서명 오류 " + i);
            MessageSignature.STREAM_CODEC.encode(signatures, signature);
            incoming(i, message, cache);
            boolean shown = !message.isFullyFiltered();
            out.writeByte(trust(message, false)).writeBoolean(shown);
            seen.addPending(signature, shown);
            if (i > 24 && i % 7 == 0) {
                ++deleted;
                var packed = i % 2 == 0 ? signature.pack(cache) : new MessageSignature.Packed(signature);
                packet(ClientboundDeleteChatPacket.STREAM_CODEC, new ClientboundDeleteChatPacket(packed));
                seen.ignorePending(signature);
            } else out.writeVarInt(0);
        }
        System.out.printf("Java: %d signatures (%d signed commands), %d deletes%n", COUNT, commands, deleted);
        return signatures;
    }

    static void scenario(String name, RemoteChatSession session, PlayerChatMessage... messages) throws Exception {
        var validator = session.createMessageValidator(ProfilePublicKey.EXPIRY_GRACE_PERIOD);
        var cache = MessageSignatureCache.createDefault();
        out.writeUtf(name);
        playerInfo(session);
        out.writeVarInt(messages.length);
        int index = 0;
        for (var message : messages) {
            incoming(index++, message, cache);
            var validated = validator.updateAndValidate(message);
            out.writeBoolean(validated != null).writeByte(trust(validated, false)).writeByte(trust(validated, true));
        }
    }

    static void scenarios() throws Exception {
        var encoder = local.createMessageEncoder(sender);
        var remote = local.asRemote();
        var messages = new PlayerChatMessage[6];
        for (int i = 0; i < messages.length; ++i) {
            var link = new SignedMessageLink(i, sender, local.sessionId());
            var limit = now.minus(PlayerChatMessage.MESSAGE_EXPIRES_AFTER_CLIENT);
            var time = i < 2 ? limit.minusMillis(1 - i) : now;
            var body = new SignedMessageBody("메시지 " + i, time, -i, LastSeenMessages.EMPTY);
            messages[i] = new PlayerChatMessage(link, encoder.pack(body), body, decorated(i, body.content()), FilterMask.PASS_THROUGH);
        }
        var first = messages[0];
        var bad = new PlayerChatMessage(first.link(), messages[1].signature(), first.signedBody(), null, first.filterMask());
        var missing = new PlayerChatMessage(first.link(), null, first.signedBody(), null, first.filterMask());
        System.out.println("다음은 고의로 잘못된 서명과 순서, 만료된 키를 넣는 거부 검사입니다.");
        out.writeVarInt(8);
        scenario("trust", remote, messages);
        scenario("gap", remote, first, first, messages[3], messages[5]);
        scenario("order", remote, messages[1], first, messages[2]);
        scenario("changed", remote, first, first.withUnsignedContent(Component.literal("수정")), messages[1]);
        scenario("invalid", remote, bad, messages[1]);
        scenario("missing", remote, missing, messages[1]);
        scenario("expired", new RemoteChatSession(local.sessionId(), certificate(now.minus(ProfilePublicKey.EXPIRY_GRACE_PERIOD).minusSeconds(60))), first);
        scenario("grace", new RemoteChatSession(local.sessionId(), certificate(now.minusSeconds(60))), messages[2]);
    }

    static void verify(FriendlyByteBuf in, FriendlyByteBuf signatures, String origin) throws Exception {
        var id = in.readUUID();
        var sessionId = in.readUUID();
        in.skipBytes(24);
        in.readUtf();
        in.readUtf();
        var serviceKey = SigningCryptoUtils.byteToPublicKey(in.readByteArray());
        var sessionData = new FriendlyByteBuf(Unpooled.wrappedBuffer(in.readByteArray()));
        var data = ServerboundChatSessionUpdatePacket.STREAM_CODEC.decode(sessionData).chatSession();
        if (sessionData.isReadable() || !sessionId.equals(data.sessionId())) throw new AssertionError("세션 오류");
        sessionData.release();
        var remote = data.validate(new GameProfile(id, NAME), SignatureValidator.from(serviceKey, "SHA1withRSA"));
        var decoder = remote.createMessageDecoder(id);
        var seen = new LastSeenMessagesValidator(LastSeenMessages.LAST_SEEN_MESSAGES_MAX_LENGTH);
        in.readByteArray();
        in.readByteArray();
        in.readByteArray();
        if (in.readVarInt() != COUNT) throw new AssertionError("메시지 수 오류");
        for (int i = 0; i < COUNT; ++i) {
            String text = in.readUtf();
            Instant time = Instant.ofEpochMilli(in.readLong());
            long salt = in.readLong();
            String command = in.readUtf();
            in.readUtf();
            in.readByteArray();
            in.skipBytes(MessageSignature.BYTES);
            var sent = new FriendlyByteBuf(Unpooled.wrappedBuffer(in.readByteArray()));
            var update = command.isEmpty() ? ServerboundChatPacket.STREAM_CODEC.decode(sent).lastSeenMessages()
                    : ServerboundChatCommandSignedPacket.STREAM_CODEC.decode(sent).lastSeenMessages();
            if (sent.isReadable()) throw new AssertionError("패킷 길이 오류");
            sent.release();
            var body = new SignedMessageBody(text, time, salt, seen.applyUpdate(update));
            var signature = MessageSignature.STREAM_CODEC.decode(signatures);
            var decoded = decoder.unpack(signature, body);
            if (decoded.link().index() != i) throw new AssertionError("서명 순서 오류 " + i);
            seen.addPending(signature);
            in.readByteArray();
            in.skipBytes(2);
            in.readByteArray();
        }
        if (signatures.isReadable()) throw new AssertionError("남은 서명");
        System.out.printf("%s -> Java SignedMessageChain.Decoder: %d/%d%n", origin, COUNT, COUNT);
    }

    public static void main(String[] args) throws Exception {
        SharedConstants.tryDetectVersion();
        Bootstrap.bootStrap();
        var path = Path.of(args.length > 0 ? args[0] : "build/signing/oracle.bin");
        if (args.length == 2) {
            verify(new FriendlyByteBuf(Unpooled.wrappedBuffer(Files.readAllBytes(path))),
                   new FriendlyByteBuf(Unpooled.wrappedBuffer(Files.readAllBytes(Path.of(args[1])))), "C++");
        } else {
            header();
            var signatures = chain();
            verify(new FriendlyByteBuf(out.duplicate()), signatures, "Java");
            signatures.release();
            scenarios();
            Files.createDirectories(path.toAbsolutePath().getParent());
            Files.write(path, ByteBufUtil.getBytes(out));
        }
        out.release();
    }
}
