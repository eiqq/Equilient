import java.io.BufferedWriter;
import java.nio.file.*;
import java.util.*;
import java.net.URI;
import net.minecraft.SharedConstants;
import net.minecraft.server.Bootstrap;
import net.minecraft.server.ServerLinks;
import net.minecraft.network.chat.Component;
import net.minecraft.network.chat.contents.TranslatableContents;
import net.minecraft.client.gui.screens.*;
import net.minecraft.util.CommonLinks;
import com.mojang.blaze3d.platform.Window;
import com.mojang.blaze3d.platform.TextInputManager;
import com.mojang.serialization.JsonOps;
import com.mojang.serialization.Lifecycle;
import io.netty.buffer.Unpooled;
import net.minecraft.client.*;
import net.minecraft.client.gui.GuiGraphicsExtractor;
import net.minecraft.client.gui.screens.dialog.*;
import net.minecraft.client.gui.screens.inventory.*;
import net.minecraft.client.gui.screens.advancements.AdvancementsScreen;
import net.minecraft.client.gui.screens.achievement.StatsScreen;
import net.minecraft.client.input.*;
import net.minecraft.client.multiplayer.ClientAdvancements;
import net.minecraft.client.multiplayer.ClientPacketListener;
import net.minecraft.client.multiplayer.PlayerInfo;
import net.minecraft.client.gui.screens.social.PlayerEntry;
import net.minecraft.client.gui.screens.social.SocialInteractionsScreen;
import net.minecraft.stats.Stats;
import net.minecraft.advancements.*;
import net.minecraft.network.protocol.game.ClientboundUpdateAdvancementsPacket.PositionedAdvancement;
import net.minecraft.client.multiplayer.ClientCommonPacketListenerImpl;
import net.minecraft.client.resources.server.*;
import net.minecraft.network.protocol.configuration.ConfigurationProtocols;
import net.minecraft.client.renderer.*;
import net.minecraft.client.renderer.state.GameRenderState;
import net.minecraft.client.renderer.state.gui.GuiRenderState;
import net.minecraft.client.renderer.texture.*;
import net.minecraft.client.resources.language.ClientLanguage;
import net.minecraft.client.resources.metadata.gui.GuiMetadataSection;
import net.minecraft.client.resources.model.sprite.AtlasManager;
import net.minecraft.client.resources.sounds.SoundInstance;
import net.minecraft.client.sounds.SoundEngine;
import net.minecraft.client.sounds.SoundManager;
import net.minecraft.core.*;
import net.minecraft.core.registries.Registries;
import net.minecraft.core.registries.BuiltInRegistries;
import net.minecraft.data.AtlasIds;
import net.minecraft.locale.Language;
import net.minecraft.nbt.Tag;
import net.minecraft.network.FriendlyByteBuf;
import net.minecraft.network.RegistryFriendlyByteBuf;
import net.minecraft.network.protocol.Packet;
import net.minecraft.network.protocol.common.*;
import net.minecraft.network.protocol.game.*;
import net.minecraft.resources.Identifier;
import net.minecraft.server.dialog.Dialog;
import net.minecraft.util.TimeSource;
import net.minecraft.util.Util;
import net.minecraft.world.item.ItemStack;
import net.minecraft.world.item.Items;
import net.minecraft.world.level.block.Blocks;
import net.minecraft.world.level.block.entity.*;

// dev/tools/oracle.sh Menus --tables
// dev/tools/oracle.sh Menus dev/packs.txt build/menus/oracle.tsv
public class Menus {
    static void tables() throws Exception {
        try (var out = Files.newBufferedWriter(Path.of("data/menu_faces.tsv"))) {
            var skin = net.minecraft.client.resources.DefaultPlayerSkin.class;
            var defaults = (net.minecraft.world.entity.player.PlayerSkin[])Fonts.field(skin, "DEFAULT_SKINS").get(null);
            for (int i = 0; i < defaults.length; i++)
                out.write(net.minecraft.client.resources.DefaultPlayerSkin.get(new UUID(0, i)).body().texturePath() + "\n");
        }
        try (var out = Files.newBufferedWriter(Path.of("data/menu_stats.tsv"))) {
            for (var id : net.minecraft.core.registries.BuiltInRegistries.CUSTOM_STAT)
                out.write(id + "\t" + net.minecraft.stats.Stats.CUSTOM.get(id).format(12345) + "\n");
        }
        try (var out = Files.newBufferedWriter(Path.of("data/menu_links.tsv"))) {
            for (var kind : ServerLinks.KnownLinkType.values()) {
                var label = kind.create(URI.create("https://example.invalid")).displayName();
                out.write(Gui.get(kind, "id") + "\t" + ((TranslatableContents)label.getContents()).getKey() + "\n");
            }
        }
        try (var out = Files.newBufferedWriter(Path.of("data/menu_constants.tsv"))) {
            var version = SharedConstants.getCurrentVersion();
            out.write("bugs\t" + (version.dataVersion().isSideSeries() ? "" : CommonLinks.SNAPSHOT_BUGS_FEEDBACK) + "\n");
            out.write("feedback\t" + (version.stable() ? CommonLinks.RELEASE_FEEDBACK : CommonLinks.SNAPSHOT_FEEDBACK) + "\n");
            out.write("buy\t" + CommonLinks.BUY_MINECRAFT_JAVA + "\n");
            for (var frame : (String[])Fonts.field(LoadingDotsText.class, "FRAMES").get(null)) out.write("dots\t" + frame + "\n");
            out.write("interval\t" + Fonts.field(LoadingDotsText.class, "INTERVAL_MS").get(null) + "\n");
        }
    }

    static final List<String> events = new ArrayList<>();
    static final URI URL = URI.create("https://example.invalid/path");
    static final BlockPos POS = new BlockPos(12, 64, -48);
    static RegistryAccess.Frozen registries;
    static ServerLinks links = new ServerLinks(List.of(ServerLinks.Entry.custom(Component.literal("Site"), URL),
        ServerLinks.KnownLinkType.SUPPORT.create(URL), ServerLinks.Entry.custom(Component.literal("Docs"), URL)));
    static String bytes(io.netty.buffer.ByteBuf buf) {
        try { return io.netty.buffer.ByteBufUtil.hexDump(buf); }
        finally { buf.release(); }
    }
    static void send(Packet<?> packet) {
        try {
            var buf = new RegistryFriendlyByteBuf(Unpooled.buffer(), registries);
            var codec = packet.getClass().getField("STREAM_CODEC").get(null);
            var protocol = configuration ? ConfigurationProtocols.SERVERBOUND_TEMPLATE.details() : GameProtocols.SERVERBOUND_TEMPLATE.details();
            protocol.listPackets((type, id) -> {
                if (type.equals(packet.type())) buf.writeVarInt(id);
            });
            if (!buf.isReadable()) throw new AssertionError(packet);
            @SuppressWarnings("unchecked") var encoder = (net.minecraft.network.codec.StreamCodec<Object,Object>)codec;
            encoder.encode(buf, packet);
            events.add("P" + bytes(buf));
        } catch (Exception e) { throw new RuntimeException(e); }
    }
    static class Transport extends net.minecraft.network.Connection {
        Transport() { super(null); }
        public void send(Packet<?> packet) { Menus.send(packet); }
        public void disconnect(Component reason) { events.add("disconnect"); }
    }
    static final UUID PEER = new UUID(0, 1);
    static PlayerInfo peer;
    static class Messages extends net.minecraft.client.gui.components.ChatComponent {
        Messages() { super(null); }
        public void addClientSystemMessage(Component line) { events.add("chat=" + line.getString()); }
    }
    static class Connection extends ClientPacketListener implements DialogConnectionAccess {
        public Collection<PlayerInfo> getOnlinePlayers() { return List.of(peer); }
        public Collection<UUID> getOnlinePlayerIds() { return List.of(PEER); }
        public PlayerInfo getPlayerInfo(UUID id) { return id.equals(PEER) ? peer : null; }
        public Map<UUID, PlayerInfo> getSeenPlayers() { return Map.of(); }
        Connection() { super(null, null, null); }
        public void send(Packet<?> packet) { Menus.send(packet); }
        public void disconnect(Component reason) { events.add("disconnect"); }
        public void runCommand(String command, Screen active) { send(new ServerboundChatCommandPacket(command)); screens.setScreen(active); }
        public void openDialog(Holder<Dialog> dialog, Screen parent) { events.add("dialog"); }
        public void sendCustomAction(Identifier id, Optional<Tag> data) { send(new ServerboundCustomClickActionPacket(id, data)); }
        public ServerLinks serverLinks() { return showLinks ? links : ServerLinks.EMPTY; }
        public RegistryAccess.Frozen registryAccess() { return registries; }
    }
    static class Sounds extends SoundManager {
        Sounds() { super(null); }
        public SoundEngine.PlayResult play(SoundInstance s) {
            try {
                var base = net.minecraft.client.resources.sounds.AbstractSoundInstance.class;
                events.add("S" + s.getIdentifier() + "," + Float.floatToIntBits(Fonts.field(base, "volume").getFloat(s)) + "," + Float.floatToIntBits(Fonts.field(base, "pitch").getFloat(s)));
            } catch (Exception e) { throw new RuntimeException(e); }
            return null;
        }
    }
    static class Screens extends net.minecraft.client.gui.Gui {
        Screens() { super(null, null, null); }
        Screen current;
        public Screen screen() { return current; }
        public void setScreen(Screen next) {
            if (next != current) events.add(next == null ? "close" : next instanceof WaitingForResponseScreen ? "wait" : "open");
            if (current != null) current.clearFocus();
            current = next;
        }
    }
    static class Keyboard extends KeyboardHandler {
        Keyboard() { super(null); }
        public void setClipboard(String s) { events.add("copy=" + s); }
    }
    static class Silent extends GameNarrator {
        Silent() { super(null); }
        public boolean isActive() { return false; }
        public void saySystemNow(Component message) {}
    }
    static class Input extends TextInputManager {
        Input() { super(null); }
        public void setTextInputArea(int x, int y, int w, int h) {}
        public void startTextInput(Object owner) {}
        public void stopTextInput(Object owner) {}
    }
    static class Player extends Hud.Player {
        public boolean mayBuild() { return true; }
        public int getScore() { return 12345; }
        public Component getName() { return Component.literal("Tester"); }
    }
    static Connection connection;
    static Screens screens;
    static void prepare(Minecraft mc) throws Exception {
        Gui.option(mc, "textureFiltering", TextureFilteringMethod.NONE);
        Gui.option(mc, "menuBackgroundBlurriness", 5);
        Gui.option(mc, "musicToast", MusicToastDisplayState.NEVER);
        Gui.option(mc, "backgroundForChatOnly", true);
        Gui.option(mc, "textBackgroundOpacity", .5);
        Gui.set(mc, "font", Fonts.font);
        Gui.set(mc, "itemModelResolver", new net.minecraft.client.renderer.item.ItemModelResolver(null));
        Gui.set(mc, "fontFilterFishy", Fonts.strictFont);
        Gui.set(mc, "window", Fonts.blank(Window.class));
        Gui.set(mc, "deltaTracker", Fonts.blank(DeltaTracker.Timer.class));
        Gui.set(mc, "narrator", Fonts.blank(Silent.class));
        Gui.set(mc, "textInputManager", new Input());
        Gui.set(mc, "keyboardHandler", Fonts.blank(Keyboard.class));
        Gui.set(mc, "soundManager", Fonts.blank(Sounds.class));
        Gui.set(mc, "gui", screens = Fonts.blank(Screens.class));
        Fonts.field(net.minecraft.client.gui.Gui.class, "hud").set(screens, Fonts.blank(net.minecraft.client.gui.Hud.class));
        Fonts.field(net.minecraft.client.gui.Gui.class, "chatListener").set(screens, new net.minecraft.client.multiplayer.chat.ChatListener(mc));
        var chat = Fonts.blank(Messages.class);
        var chatClass = net.minecraft.client.gui.components.ChatComponent.class;
        Fonts.field(chatClass, "minecraft").set(chat, mc);
        Fonts.field(chatClass, "trimmedMessages").set(chat, new ArrayList<>());
        Fonts.field(chatClass, "recentChat").set(chat, new net.minecraft.util.ArrayListDeque<String>(100));
        Gui.set(screens.hud, "chat", chat);
        Gui.option(mc, "chatScale", 1.0);
        Gui.option(mc, "chatLineSpacing", 0.0);
        Gui.option(mc, "chatOpacity", 1.0);
        Gui.option(mc, "chatHeightFocused", 1.0);
        Gui.option(mc, "chatHeightUnfocused", .4);
        Gui.option(mc, "chatWidth", 1.0);
        Gui.option(mc, "chatColors", true);
        Gui.set(mc, "offlineDeveloperMode", true);
        Gui.set(mc, "playerSocialManager", Fonts.blank(net.minecraft.client.gui.screens.social.PlayerSocialManager.class));
        var updates = Fonts.blank(net.minecraft.client.gui.screens.social.RemoteFriendListUpdateHandler.class);
        Gui.set(updates, "updateListeners", new HashSet<>());
        Gui.set(mc.getPlayerSocialManager(), "remoteFriendListUpdateHandler", updates);
        Gui.set(mc.getPlayerSocialManager(), "hiddenPlayers", new HashSet<UUID>());
        Gui.set(mc, "reportingContext", net.minecraft.client.multiplayer.chat.report.ReportingContext.create(null, com.mojang.authlib.minecraft.UserApiService.OFFLINE));
        Gui.set(mc, "user", new User("Tester", new UUID(0,0), "", Optional.empty(), Optional.empty()));
        peer = new PlayerInfo(new com.mojang.authlib.GameProfile(PEER, "Peer"), false);
        Gui.set(peer, "skinLookup", (java.util.function.Supplier<?>)() -> net.minecraft.client.resources.DefaultPlayerSkin.get(PEER));
        Gui.set(mc, "userPropertiesFuture", java.util.concurrent.CompletableFuture.completedFuture(com.mojang.authlib.minecraft.UserApiService.OFFLINE_PROPERTIES));
        Gui.input(InputType.MOUSE);
        var renderer = Fonts.blank(GameRenderer.class);
        Gui.set(mc, "gameRenderer", renderer);
        Gui.set(renderer, "mainCamera", Fonts.blank(Camera.class));
        Gui.set(renderer, "gameRenderState", new GameRenderState());
        Gui.set(renderer, "useUiLightmap", true);
        Gui.set(renderer, "panorama", Fonts.blank(Panorama.class));
        var player = Fonts.blank(Player.class);
        player.setId(421);
        player.setUUID(new UUID(0,0));
        player.world = Fonts.blank(net.minecraft.client.multiplayer.ClientLevel.class);
        player.slots = new net.minecraft.world.entity.player.Inventory(player, null);
        Fonts.field(net.minecraft.client.player.LocalPlayer.class,"chatAbilities").set(player, net.minecraft.client.multiplayer.chat.ChatAbilities.NO_RESTRICTIONS);
        Fonts.field(net.minecraft.client.player.LocalPlayer.class, "connection").set(player, connection = Fonts.blank(Connection.class));
        Fonts.field(ClientCommonPacketListenerImpl.class, "minecraft").set(connection, mc);
        mc.player = player;
        mc.gameMode = new net.minecraft.client.multiplayer.MultiPlayerGameMode(mc, connection);
        Gui.option(mc, "autoSuggestions", true);
        var empty = new MappedRegistry<>(Registries.DIALOG, Lifecycle.stable());
        var data = Dialog.DIRECT_CODEC.parse(JsonOps.INSTANCE,
            com.google.gson.JsonParser.parseString("{type:'server_links',title:'Links',external_title:'Site menu',exit_action:{label:'Close'}}")).getOrThrow();
        Registry.register(empty, Identifier.withDefaultNamespace("server_links"), data);
        registries = new RegistryAccess.ImmutableRegistryAccess(List.of(empty, BuiltInRegistries.STAT_TYPE, BuiltInRegistries.CUSTOM_STAT,
            BuiltInRegistries.ITEM, BuiltInRegistries.DATA_COMPONENT_TYPE, BuiltInRegistries.GAME_RULE)).freeze();  // 26.4.1 의 규칙 패킷은 번호로 적는다
        Fonts.field(net.minecraft.world.level.Level.class, "registryAccess").set(player.world, registries);
        Fonts.field(ClientPacketListener.class, "enabledFeatures").set(connection, net.minecraft.world.flag.FeatureFlags.VANILLA_SET);
        Fonts.field(ClientCommonPacketListenerImpl.class, "commandSuggestions").set(connection, net.minecraft.commands.SuggestionBox.EMPTY);
        Fonts.field(ClientPacketListener.class, "suggestionsProvider").set(connection,
            new net.minecraft.client.multiplayer.ClientSuggestionContext(connection, mc, net.minecraft.server.permissions.PermissionSet.NO_PERMISSIONS));
    }
    // 전송한 원본 NBT로 두 쪽을 시작한다.
    static String input;
    static Screen dialog(String json) { return dialog(json, null); }
    static Screen dialog(String json, Screen parent) {
        var data = Dialog.DIRECT_CODEC.parse(JsonOps.INSTANCE, com.google.gson.JsonParser.parseString(json)).getOrThrow();
        var buf = new RegistryFriendlyByteBuf(Unpooled.buffer(), registries);
        net.minecraft.network.codec.StreamCodec<? super RegistryFriendlyByteBuf, ClientboundShowDialogPacket> codec =
            configuration ? ClientboundShowDialogPacket.CONTEXT_FREE_STREAM_CODEC : ClientboundShowDialogPacket.STREAM_CODEC;
        codec.encode(buf, new ClientboundShowDialogPacket(Holder.direct(data)));
        input = io.netty.buffer.ByteBufUtil.hexDump(buf);
        var value = codec.decode(buf).dialog().value();
        buf.release();
        return DialogScreens.createFromData(value, parent, connection);
    }
    static Screen resourcePack(Minecraft mc, boolean required) throws Exception {
        var packet = new ClientboundResourcePackPushPacket(new UUID(1, 2), URL.toString(), "", required, Optional.of(Component.literal("Textures!")));
        var buf = Unpooled.buffer();
        ClientboundResourcePackPushPacket.STREAM_CODEC.encode(buf, packet);
        input = bytes(buf);
        var constructor = Class.forName("net.minecraft.client.multiplayer.ClientCommonPacketListenerImpl$PackConfirmScreen").getDeclaredConstructors()[0];
        constructor.setAccessible(true);
        // 실제 승인·거절 콜백과 패킷 인코더를 쓰되 내려받기와 갱신은 예약하지 않는다.
        var transport = Fonts.blank(Transport.class);
        Fonts.field(ClientCommonPacketListenerImpl.class, "connection").set(connection, transport);
        var source = Fonts.blank(DownloadedPackSource.class);
        var sender = DownloadedPackSource.class.getDeclaredMethod("createPackResponseSender", net.minecraft.network.Connection.class);
        sender.setAccessible(true);
        var manager = new ServerPackManager(null, (PackLoadFeedback)sender.invoke(null, transport), null, () -> {}, ServerPackManager.PackPromptStatus.PENDING);
        Gui.set(source, "manager", manager);
        Gui.set(mc, "downloadedPackSource", source);
        var request = Class.forName(constructor.getDeclaringClass().getName() + "$PendingRequest").getDeclaredConstructors()[0];
        request.setAccessible(true);
        return (Screen)constructor.newInstance(connection, mc, null, List.of(request.newInstance(packet.id(), URL.toURL(), "")), required, packet.prompt().get());
    }

    static Screen tree(Minecraft mc) {
        // GUI 아틀라스의 위치·장식과 화면의 정점을 독립적으로 비교한다.
        var patch = net.minecraft.core.component.DataComponentPatch.builder().remove(net.minecraft.core.component.DataComponents.ITEM_MODEL).build();
        var icon = new net.minecraft.world.item.ItemStackTemplate(Items.DIAMOND, patch);
        var want = AdvancementRequirements.allOf(List.of("win"));
        var root = Advancement.Builder.advancement().requirements(want).rootDisplay(icon, Component.literal("Root"), Component.literal("First"),
                Gui.id("gui/advancements/backgrounds/adventure"), AdvancementType.TASK, false, false, false).build(Gui.id("test/root"));
        var child = Advancement.Builder.advancement().parent(root).requirements(want).display(icon, Component.literal("Goal"), Component.literal("Second"),
                AdvancementType.GOAL, false, false, false).build(Gui.id("test/goal"));
        var progress = new AdvancementProgress();
        progress.update(want);
        progress.grantProgress("win");
        var packet = new ClientboundUpdateAdvancementsPacket(true, List.of(new PositionedAdvancement(root, 0, 0), new PositionedAdvancement(child, 1, 1)),
            Set.of(), Map.of(root.id(), progress), false);
        var buf = new RegistryFriendlyByteBuf(Unpooled.buffer(), registries);
        ClientboundUpdateAdvancementsPacket.STREAM_CODEC.encode(buf, packet);
        input = io.netty.buffer.ByteBufUtil.hexDump(buf);
        var model = new ClientAdvancements(mc, null);
        model.update(ClientboundUpdateAdvancementsPacket.STREAM_CODEC.decode(buf));
        buf.release();
        return new AdvancementsScreen(model);
    }

    static final String FORM = """
        {"type":"notice","title":"Options","body":{"type":"plain_message","contents":"Details"},"inputs":[
          {"type":"text","key":"name","label":"Name","initial":"Kim"},
          {"type":"boolean","key":"on","label":"Allow","initial":true},
          {"type":"single_option","key":"mode","label":"Mode","options":["a",{"id":"b","initial":true}]},
          {"type":"number_range","key":"size","label":"Size","start":0,"end":10,"step":0.5}
        ],"action":{"label":"Send","action":{"type":"dynamic/custom","id":"test:form","additions":{"extra":"value"}}}}
        """;
    static final String CHOICE = """
        {"type":"confirmation","title":"Choose","body":{"type":"plain_message","contents":"More information","width":60},
         "yes":{"label":"Go","width":80,"action":{"type":"custom","id":"test:yes"}},
         "no":{"label":"Stop","width":100,"action":{"type":"custom","id":"test:no","payload":{"k":"v"}}}}
        """;
    static final String GRID = """
        {"type":"multi_action","title":"Menu","columns":2,
         "actions":[{"label":"A","width":60},{"label":"B","width":80},{"label":"C"},{"label":"D"},{"label":"E"}]}
        """;
    static String script;
    static boolean showLinks, configuration;
    static <T> T find(net.minecraft.client.gui.components.events.GuiEventListener in, Class<T> type) {
        if (type.isInstance(in)) return type.cast(in);
        if (in instanceof net.minecraft.client.gui.components.events.ContainerEventHandler c) for (var child : c.children()) {
            T found = find(child, type);
            if (found != null) return found;
        }
        return null;
    }
    static String press(net.minecraft.client.gui.components.AbstractWidget w) { return "m" + (w.getX() + w.getWidth()/2) + ":" + (w.getY() + w.getHeight()/2); }
    /** 26.4 는 감추기를 플레이어의 얼굴을 눌러 여는 화면(PlayerOptionsScreen)으로 옮겼다. 누를 자리는 한 번 미리 열어 보고 정한다 */
    static String hide(Minecraft mc, int w, int h) throws Exception {
        screens.current = new SocialInteractionsScreen();
        screens.current.init(w,h);
        Gui.draw(mc, screens.current, new GuiGraphicsExtractor(mc, new GuiRenderState(), 0, 0), .25f);
        var profile = (net.minecraft.client.gui.components.Button)Fonts.field(net.minecraft.client.gui.screens.friends.FriendEntry.class, "profileButton").get(find(screens.current, PlayerEntry.class));
        String steps = "p0," + press(profile);
        profile.onPress(new MouseButtonEvent(0, 0, new MouseButtonInfo(1,0)));
        screens.current.init(w,h);
        steps += ",n0," + press((net.minecraft.client.gui.components.AbstractWidget)Gui.get(screens.current, "muteButton"));
        events.clear();
        return steps;
    }
    static Screen make(Minecraft mc, String name, int w, int h) throws Exception {
        var title = Component.literal("Test");
        var body = Component.literal("A message\nTwo lines");
        it.unimi.dsi.fastutil.booleans.BooleanConsumer answer = ok -> events.add(ok ? "yes" : "no");
        int x = w/2, y = h/2;
        String apply = "m" + x + ":" + (h - 16);
        String done = "m" + (x - 80) + ":220";
        showLinks = !name.equals("pause");
        configuration = name.equals("config");
        script = "-";
        input = "-";
        mc.level = ((Player)mc.player).world;
        switch (name) {
            case "confirm": script = "m" + (x - 70) + ":" + (y + 29); return new ConfirmScreen(answer, title, body);
            case "tab": script = "k9,k13"; return new ConfirmScreen(answer, title, body);
            case "link": script = "m" + x + ":" + (y + 29); return new ConfirmLinkScreen(answer, URL, false);
            case "trusted": script = "k27"; return new ConfirmLinkScreen(answer, URL, true);
            case "pack", "required", "accept", "decline", "reject":
                if (name.equals("accept")) script = "k9,k13";
                if (name.equals("decline") || name.equals("reject")) script = "k27";
                return resourcePack(mc, name.equals("required") || name.equals("reject"));
            case "death": script = "t19,m" + x + ":" + (h/4+80); return new DeathScreen(body, false, mc.player);
            case "respawn": script = "t20,m" + x + ":" + (h/4+80); return new DeathScreen(title, false, mc.player);
            case "hardcore": script = "t20"; return new DeathScreen(null, true, mc.player);
            case "pause": case "paused": case "custom":
                if (name.equals("custom")) {
                    var buf = Unpooled.buffer();
                    Dialog.CONTEXT_FREE_STREAM_CODEC.encode(buf, registries.lookupOrThrow(Registries.DIALOG).getValue(Identifier.withDefaultNamespace("server_links")));
                    input = bytes(buf);
                }
                return new PauseScreen(!name.equals("paused"));
            case "sleep": script = "m" + x + ":" + (h-30); return new InBedChatScreen("",false);
            case "registered": {
                var value = registries.lookupOrThrow(Registries.DIALOG).get(Identifier.withDefaultNamespace("server_links")).orElseThrow();
                var buf = new RegistryFriendlyByteBuf(Unpooled.buffer(), registries);
                ClientboundShowDialogPacket.STREAM_CODEC.encode(buf, new ClientboundShowDialogPacket(value));
                input = bytes(buf);
                return DialogScreens.createFromData(value.value(), null, connection);
            }
            case "message": mc.level = null; return new GenericMessageScreen(title);
            case "disconnected": mc.level = null; return new DisconnectedScreen(null, title, body);
            case "terrain": return new LevelLoadingScreen(new net.minecraft.client.multiplayer.LevelLoadTracker(), LevelLoadingScreen.Reason.OTHER);
            case "waiting": return GenericWaitingScreen.createWaitingWithoutButton(title, body);
            case "completed": script = "t19,k27,t1,k27"; return GenericWaitingScreen.createCompleted(title, body, title, () -> answer.accept(true));
            case "advancements": return new AdvancementsScreen(new ClientAdvancements(mc, null));
            case "social": case "hide":
                mc.getPlayerSocialManager().showPlayer(PEER);
                if (name.equals("hide")) script = hide(mc, w, h);
                return new SocialInteractionsScreen();
            case "values": {
                var values = new it.unimi.dsi.fastutil.objects.Object2IntOpenHashMap<net.minecraft.stats.Stat<?>>();
                for (var id : net.minecraft.core.registries.BuiltInRegistries.CUSTOM_STAT) values.put(Stats.CUSTOM.get(id), 12345);
                var buf = new RegistryFriendlyByteBuf(Unpooled.buffer(), registries);
                ClientboundAwardStatsPacket.STREAM_CODEC.encode(buf, new ClientboundAwardStatsPacket(values));
                input = bytes(buf);
                var counter = new net.minecraft.stats.StatsCounter();
                values.forEach((stat, value) -> counter.setValue(mc.player, stat, value));
                return new StatsScreen(null, counter);
            }
            case "stats": return new StatsScreen(null, new net.minecraft.stats.StatsCounter());
            case "loaded": return new StatsScreen(null, new net.minecraft.stats.StatsCounter());
            case "title":
                script = "c65,c54620,k13";
                return new BookSignScreen(null, mc.player, net.minecraft.world.InteractionHand.MAIN_HAND, List.of(""));
            case "lectern": {
                var stack = new ItemStack(Holder.direct(Items.WRITABLE_BOOK), 1);
                stack.set(net.minecraft.core.component.DataComponents.WRITABLE_BOOK_CONTENT,
                    new net.minecraft.world.item.component.WritableBookContent(List.of(net.minecraft.server.network.Filterable.passThrough(body.getString()),
                                                                                     net.minecraft.server.network.Filterable.passThrough(title.getString()))));
                var menu = new net.minecraft.world.inventory.LecternMenu(43, new net.minecraft.world.SimpleContainer(stack), new net.minecraft.world.inventory.SimpleContainerData(1));
                script = "m" + ((w-192)/2+121) + ":164,m" + (x+38) + ":202";
                return new LecternScreen(menu, mc.player.getInventory(), title);
            }
            case "test": script = "c90," + done; return new TestBlockEditScreen(new TestBlockEntity(POS,
                Blocks.TEST_BLOCK.defaultBlockState().setValue(net.minecraft.world.level.block.TestBlock.MODE, net.minecraft.world.level.block.state.properties.TestBlockMode.FAIL)));
            case "instance": {
                var entity = new TestInstanceBlockEntity(POS, Blocks.TEST_INSTANCE_BLOCK.defaultBlockState());
                entity.setLevel(mc.level);
                script = "m" + x + ":220";
                return new TestInstanceBlockEditScreen(entity);
            }
            case "structure": script = "c97," + done; return new StructureBlockEditScreen(new StructureBlockEntity(POS, Blocks.STRUCTURE_BLOCK.defaultBlockState()));
            case "jigsaw": script = "m" + (x+80) + ":195"; return new JigsawBlockEditScreen(new JigsawBlockEntity(POS, Blocks.JIGSAW.defaultBlockState()));
            case "block":
                script = "m" + (x-90) + ":174,m" + (x+110) + ":173,m" + (x-80) + ":" + (h/4+142);
                return new CommandBlockEditScreen(new CommandBlockEntity(POS, Blocks.COMMAND_BLOCK.defaultBlockState()) {
                    public boolean isConditional() { return false; }
                });
            case "minecart": {
                var cart = Fonts.blank(net.minecraft.world.entity.vehicle.minecart.MinecartCommandBlock.class);
                cart.setId(391);
                Gui.set(cart, "commandBlock", new CommandBlockEntity(POS, Blocks.COMMAND_BLOCK.defaultBlockState()).getCommandBlock());
                script = "m" + (x+140) + ":156,m" + (x-80) + ":" + (h/4+142);
                return new MinecartCommandBlockEditScreen(cart);
            }
            case "book": case "page":
                if (name.equals("page")) script = "m" + ((w-192)/2 + 121) + ":164";
                return new BookViewScreen(new BookViewScreen.BookAccess(List.of(body, title)));
            case "write":
                script = "c65,c54620,k13,c66,m" + (x+24) + ":201";
                return new BookEditScreen(mc.player, new ItemStack(Holder.direct(Items.WRITABLE_BOOK), 1), net.minecraft.world.InteractionHand.MAIN_HAND,
                                          net.minecraft.world.item.component.WritableBookContent.EMPTY);
            case "sign": case "hanging":
                script = "c65,c54620,k13,c66";
                return name.equals("sign") ? new SignEditScreen(new SignBlockEntity(POS, Blocks.OAK_SIGN.defaultBlockState()) {
                    public void setText(SignText text, SignTextSlot slot) {}
                }, SignTextSlot.FRONT, false) : new HangingSignEditScreen(new HangingSignBlockEntity(POS, Blocks.OAK_HANGING_SIGN.defaultBlockState()) {
                    public void setText(SignText text, SignTextSlot slot) {}
                }, SignTextSlot.BACK, false);
            case "notice": script = apply; return dialog("{type:'notice',title:'Welcome',body:{type:'plain_message',contents:'Hello!'}}");
            case "choice": script = "m" + (x-50) + ":" + (h-16); return dialog(CHOICE);
            case "cancel": script = "k27"; return dialog(CHOICE);
            case "grid": return dialog(GRID);
            case "tree": return tree(mc);
            case "item":
                return dialog("{type:'notice',title:'Item',body:{type:'item',item:{id:'minecraft:diamond',count:3,components:{'!minecraft:item_model':{}}}," +
                    "description:{contents:'First line\\nSecond',width:60},width:20,height:24}}");
            case "config": mc.level = null; script = apply; return dialog(FORM);
            case "clear": script = "r0,n0"; return dialog(GRID, new ConfirmScreen(answer, title, body));
            case "stay":
                script = keys ? "k9,k13,k13" : "k9,k9,k13,k13";  // 첫 위젯에 이미 초점이 있다
                return dialog("{type:'notice',title:'Stay',pause:false,after_action:'none',action:{label:'Send',action:{type:'custom',id:'test:stay'}}}");
            case "links": return dialog("{type:'server_links',title:'Links',exit_action:{label:'Close'}}");
            case "list": return dialog("{type:'dialog_list',title:'List',dialogs:[{type:'notice',title:'One'},{type:'notice',title:'Two',external_title:'2'}]}");
            case "form": script = apply; return dialog(FORM);
            case "editform": script = "m" + x + ":112,c88,m" + x + ":141,m" + x + ":170,m" + (x+52) + ":198," + apply; return dialog(FORM);
            case "scroll": case "focus":
                script = name.equals("scroll") ? "w-2" : "w-80,k9,k9";
                return dialog("{type:'notice',title:'Scroll',body:[" + "{type:'plain_message',contents:'Line'},".repeat(28) + "{type:'plain_message',contents:'End'}]}");
            case "command": script = apply; return dialog(FORM.replace("\"type\":\"notice\"", "\"type\":\"notice\",\"pause\":false,\"after_action\":\"none\"")
                .replace("\"dynamic/custom\",\"id\":\"test:form\",\"additions\":{\"extra\":\"value\"}", "\"dynamic/run_command\",\"template\":\"/probe $(name) $(mode) $(on) $(size) $(missing)\""));
            case "multi": return dialog("{type:'notice',title:'Text',inputs:[{type:'text',key:'x',label:'Input',initial:'ABC',multiline:{height:58},max_length:120}]}");
            case "locked": script = "k27"; return dialog("{type:'notice',title:'Locked',can_close_with_escape:false}");
            case "wait": case "w21": case "w101":
                script = apply + (name.equals("wait") ? "" : ",n0,t" + name.substring(1));
                return dialog("{type:'notice',title:'Wait',pause:false,after_action:'wait_for_response'}");
            default: throw new AssertionError(name);
        }
    }

    static final String[] names = ("confirm tab link trusted pack required death respawn hardcore pause paused message disconnected " +
        "terrain waiting completed advancements stats book page write sign hanging notice choice cancel grid links list form editform scroll focus command multi locked wait " +
        "loaded title lectern test instance structure jigsaw block minecart w21 w101 custom registered sleep accept decline reject stay clear config values social hide item tree").split(" ");
    static boolean keys;
    static void frame(BufferedWriter out, Minecraft mc, String name, int width, int height, int scale) throws Exception {
        var window = mc.getWindow();
        Gui.set(window, "framebufferWidth", width);
        Gui.set(window, "framebufferHeight", height);
        window.setGuiScale(scale);
        var ws = mc.gameRenderer.gameRenderState().windowRenderState;
        ws.guiScale = scale;
        ws.width = width;
        ws.height = height;
        var state = new GuiRenderState();
        var g = new GuiGraphicsExtractor(mc, state, 0, 0);
        int w = g.guiWidth(), h = g.guiHeight();
        events.clear();
        Gui.input(keys ? InputType.KEYBOARD_TAB : InputType.MOUSE);
        var s = screens.current = make(mc, name, w, h);
        s.init(w,h);
        if (s instanceof CommandBlockEditScreen block) block.updateGui();
        if (name.equals("loaded") || name.equals("values")) ((StatsScreen)s).onStatsUpdated();
        // 이 클라이언트에 없는 기능만 잠근다.
        if (s instanceof PauseScreen) for (var c : s.children()) if (c instanceof net.minecraft.client.gui.components.Button button)
            if (button.getMessage().equals(Component.translatable("menu.options")) || button.getMessage().equals(Component.translatable("options.worldOptions.button")))
                button.active = false;
        for (String step : script.split(",")) {
            if (step.equals("-")) continue;
            String[] xy = step.substring(1).split(":");
            int n = Integer.parseInt(xy[0]);
            switch (step.charAt(0)) {
                case 't' -> { for (int i = 0; i < n; ++i) s.tick(); }
                case 'n' -> { s.removed(); s = screens.current; s.init(w,h); }
                case 'r' -> connection.clearDialog();
                case 'p' -> Gui.draw(mc, s, new GuiGraphicsExtractor(mc, new GuiRenderState(), 0, 0), .25f);
                case 'm' -> {
                    Gui.input(InputType.MOUSE);
                    var e = new MouseButtonEvent(n, Integer.parseInt(xy[1]), new MouseButtonInfo(1,0));
                    s.mouseClicked(e, false);
                    s.mouseReleased(e);
                }
                case 'k' -> Gui.key(s, new KeyEvent(n == 9 ? 43 : n == 13 ? 40 : 41, n, 0, false));
                case 'c' -> s.charTyped(new CharacterEvent(n));
                case 'w' -> { Gui.input(InputType.MOUSE); s.mouseScrolled(w/2, h/2, 0, n); }
                default -> throw new AssertionError(step);
            }
        }
        if (name.equals("hide") && !mc.getPlayerSocialManager().isHidden(PEER)) throw new AssertionError("hide failed");
        var portrait = find(s, net.minecraft.client.gui.screens.social.EntityPortraitWidget.class);  // 인물 그림은 여기서 안 본다 (Pictures)
        if (portrait != null) Fonts.field(net.minecraft.client.gui.components.AbstractWidget.class, "visible").set(portrait, false);
        Gui.draw(mc, s, g, .25f);
        s.removed();
        StringBuilder b = new StringBuilder("F\t" + name + "\t" + width + "\t" + height + "\t" + scale + "\t" + script + "\t" + input + "\n");
        var keys = new TreeMap<String,Integer>();
        for (var e : events) b.append("A\t").append(e).append('\n');
        Gui.extractElements(b, state);
        Gui.extractDraws(b, keys, state, scale);
        for (var e : keys.entrySet()) out.write("T\t" + e.getKey() + "\t" + e.getValue() + "\n");
        out.append(b).append("Z\n");
        Gui.frames++;
    }
    static void pack(BufferedWriter out, List<Path> paths, int id, boolean probe) throws Exception {
        var stack = new ArrayList<>(Fonts.openPack("vanilla", paths.getFirst()));
        stack.addAll(Fonts.openPack("lang", Path.of("build/fonts/assets")));
        if (id != 0) stack.addAll(Fonts.openPack("extra", paths.get(id)));
        try (var resources = new Gui.GuiResources(stack)) {
            Fonts.loadFonts(resources, false, false);
            var mc = Minecraft.getInstance();
            prepare(mc);
            var p = new SpriteLoader(Sheets.GUI_SHEET, 16384).loadAndStitch(resources, AtlasIds.GUI, 0, Runnable::run, Set.of(GuiMetadataSection.TYPE)).join();
            p.readyForUpload().join();
            try (var light = new UiLightmap(); var textures = new TextureManager(resources); var atlases = new AtlasManager(textures, 0)) {
                Gui.set(mc.gameRenderer, "uiLightmap", light);
                Gui.set(mc, "atlasManager", atlases);
                Gui.set(mc, "textureManager", textures);
                Gui.set(mc, "playerSkinRenderCache", Fonts.skins(textures));
                var atlas = atlases.getAtlasOrThrow(AtlasIds.GUI);
                Gui.set(atlas, "texturesByName", p.regions());
                Gui.set(atlas, "missingSprite", p.regions().get(MissingTextureAtlasSprite.getLocation()));
                Fonts.texture(textures, atlas, Gui.texture("minecraft:gui"));
                out.write("P\t" + id + "\n");
                for (String lang : List.of("en_us", "ko_kr")) {
                    Language.inject(ClientLanguage.loadFrom(resources, List.of("en_us", lang).stream().distinct().toList(), false));
                    out.write("L\t" + lang + "\n");
                    for (int[] size : new int[][]{{853,479,1},{1280,720,2},{1367,769,3},{1920,1080,4}}) {
                        var errors = new ArrayList<Throwable>();
                        for (String name : names) try {
                            frame(out, mc, name, size[0], size[1], size[2]);
                        } catch (Throwable e) {
                            System.err.println("Failed: " + name + " " + e);
                            errors.add(e);
                        }
                        out.flush();
                        if (!errors.isEmpty()) {
                            var failed = new HashSet<String>();
                            for (var e : errors) if (failed.add(e.toString())) e.printStackTrace();
                            throw new AssertionError("Failed " + errors.size());
                        }
                        if (probe) return;
                    }
                }
            } finally {
                for (var sprite : p.regions().values()) sprite.contents().close();
                Fonts.fonts.close();
            }
        }
    }
    static void run(String[] args) throws Exception {
        var lookup = net.minecraft.data.registries.VanillaRegistries.createWorldLookup();
        BuiltInRegistries.DATA_COMPONENT_INITIALIZERS.build(lookup).forEach(net.minecraft.core.component.DataComponentInitializers.PendingComponents::apply);
        com.mojang.blaze3d.systems.RenderSystem.initRenderThread();
        Fonts.installDevice();
        net.minecraft.client.core.registries.BuiltInClientRegistries.bootStrap();
        DialogScreens.bootstrap();
        net.minecraft.client.gui.screens.dialog.body.DialogBodyHandlers.bootstrap();
        net.minecraft.client.gui.screens.dialog.input.InputControlHandlers.bootstrap();
        var paths = Files.readAllLines(Path.of(args[0])).stream().filter(s -> !s.isBlank()).map(s -> Path.of(s.split("\t")[1])).toList();
        if (!Files.exists(Path.of("build/fonts/assets/assets/minecraft/lang/ko_kr.json"))) throw new IllegalStateException("build/fonts/assets");
        List<Integer> packs = new ArrayList<>(List.of(0));
        for (int i = 1; i < paths.size(); i++) {
            try (var extra = new Gui.GuiResources(Fonts.openPack("extra", paths.get(i)))) {
                var changed = extra.listResources("textures/gui/sprites", name -> name.getNamespace().equals("minecraft") && name.getPath().endsWith(".png"));
                long n = changed.keySet().stream().filter(k -> Files.exists(paths.getFirst().resolve("assets/minecraft/" + k.getPath()))).count();
                if (n > 0) {
                    System.out.println(i + ": " + n + " GUI sprites");
                    packs.add(i);
                }
            }
        }
        boolean probe = args.length == 3;
        keys = probe && args[2].equals("keys");  // 모든 화면을 키보드로 연 것처럼 (setInitialFocus). build/menus/keys.tsv
        try (var out = Files.newBufferedWriter(Path.of(args[1]))) {
            var serverLinks = Unpooled.buffer();
            ClientboundServerLinksPacket.STREAM_CODEC.encode(serverLinks, new ClientboundServerLinksPacket(links.untrust()));
            var tags = Unpooled.buffer();
            var payload = new net.minecraft.tags.TagNetworkSerialization.NetworkPayload(
                Map.of(Gui.id("pause_screen_additions"), it.unimi.dsi.fastutil.ints.IntList.of(0)));
            ClientboundUpdateTagsPacket.STREAM_CODEC.encode(tags, new ClientboundUpdateTagsPacket(Map.of(Registries.DIALOG, payload)));
            out.write("R\t" + bytes(serverLinks) + "\t" + bytes(tags) + "\n");
            var clock = (TimeSource.NanoTimeSource)Fonts.field(Util.class, "timeSource").get(null);
            try {
                Util.setTimeSource(TimeSource.constant(3750000000L));
                pack(out, paths, 0, probe);
                if (!probe) {
                    if (packs.size() < 2) throw new AssertionError(packs);
                    for (int i : packs.subList(1,Math.min(3,packs.size()))) pack(out, paths, i, false);
                }
                if (!probe || keys) out.write("END\t" + Gui.frames + "\n");
            } finally { Util.setTimeSource(clock); }
        }
        System.out.printf("%d frames, %d elements, %d draws%n", Gui.frames, Gui.elements, Gui.draws);
    }
    public static void main(String[] args) throws Exception {
        SharedConstants.tryDetectVersion();
        Bootstrap.bootStrap();
        if (args[0].equals("--tables")) tables(); else run(args);
        System.exit(0);
    }
}
