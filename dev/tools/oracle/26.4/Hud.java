import com.mojang.authlib.GameProfile;
import com.mojang.blaze3d.audio.ListenerTransform;
import net.minecraft.client.gui.components.PlayerTabOverlay;
import net.minecraft.client.gui.components.SubtitleOverlay;
import net.minecraft.client.multiplayer.ClientPacketListener;
import net.minecraft.client.multiplayer.PlayerInfo;
import net.minecraft.client.sounds.SoundManager;
import net.minecraft.util.TimeSource;
import net.minecraft.util.Util;
import net.minecraft.world.phys.Vec3;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.List;
import java.util.Map;
import java.util.UUID;
import net.minecraft.SharedConstants;
import net.minecraft.client.AttackIndicatorStatus;
import net.minecraft.client.CameraType;
import net.minecraft.client.Minecraft;
import net.minecraft.client.gui.GuiGraphicsExtractor;
import net.minecraft.client.gui.components.BossHealthOverlay;
import net.minecraft.client.gui.components.ChatComponent;
import net.minecraft.client.gui.components.LerpingBossEvent;
import net.minecraft.client.gui.components.debug.DebugScreenEntryList;
import net.minecraft.client.gui.contextualbar.ContextualBar;
import net.minecraft.client.gui.contextualbar.ExperienceBar;
import net.minecraft.client.multiplayer.ClientLevel;
import net.minecraft.client.multiplayer.MultiPlayerGameMode;
import net.minecraft.client.multiplayer.chat.ChatListener;
import net.minecraft.client.multiplayer.chat.GuiMessage;
import net.minecraft.client.multiplayer.chat.GuiMessageSource;
import net.minecraft.client.multiplayer.chat.GuiMessageTag;
import net.minecraft.client.player.LocalPlayer;
import net.minecraft.core.Holder;
import net.minecraft.core.registries.BuiltInRegistries;
import net.minecraft.network.chat.Component;
import net.minecraft.server.Bootstrap;
import net.minecraft.tags.TagKey;
import net.minecraft.util.RandomSource;
import net.minecraft.world.BossEvent.BossBarColor;
import net.minecraft.world.BossEvent.BossBarOverlay;
import net.minecraft.world.Difficulty;
import net.minecraft.world.effect.MobEffect;
import net.minecraft.world.effect.MobEffectInstance;
import net.minecraft.world.effect.MobEffects;
import net.minecraft.world.entity.HumanoidArm;
import net.minecraft.world.entity.ai.attributes.Attribute;
import net.minecraft.world.entity.player.Inventory;
import net.minecraft.world.food.FoodData;
import net.minecraft.world.item.ItemCooldowns;
import net.minecraft.world.item.ItemStack;
import net.minecraft.world.level.Level;
import net.minecraft.world.level.material.Fluid;
import net.minecraft.world.scores.Objective;
import net.minecraft.world.scores.ScoreHolder;
import net.minecraft.world.scores.Scoreboard;
import net.minecraft.world.scores.criteria.ObjectiveCriteria;

// 효과 색과 분류는 바닐라 레지스트리에서 가져와야 정렬과 배치가 맞는다.
class Hud {
    static void time(Minecraft mc) throws Exception { Fonts.clock(mc, 1, .25f, 1); }

    // 접속도 엔티티 등록도 없이, HUD가 읽는 값만 고정한다.
    static class Player extends LocalPlayer {
        boolean hurt;
        ClientLevel world;
        List<MobEffectInstance> effects;
        Inventory slots;
        FoodData food;
        Player() { super(null, null, null, null, null, null, false, null, null); }
        @Override public Level level() { return world; }
        @Override public float getHealth() { return hurt ? 3 : 13; }
        @Override public double getAttributeValue(Holder<Attribute> attribute) { return 20; }
        @Override public float getAbsorptionAmount() { return hurt ? 0 : 5; }
        @Override public int getArmorValue() { return 11; }
        @Override public int getAirSupply() { return hurt ? 0 : 137; }
        @Override public int getMaxAirSupply() { return 300; }
        @Override public boolean isEyeInFluid(TagKey<Fluid> fluid) { return hurt; }
        @Override public FoodData getFoodData() { return food; }
        @Override public boolean isFullyFrozen() { return false; }
        @Override public int getSleepTimer() { return hurt ? 35 : 0; }
        @Override public boolean hasEffect(Holder<MobEffect> effect) { return effects.stream().anyMatch(e -> e.getEffect().equals(effect)); }
        @Override public List<MobEffectInstance> getActiveEffects() { return effects; }
        @Override public ItemStack getOffhandItem() { return ItemStack.EMPTY; }
        @Override public HumanoidArm getMainArm() { return HumanoidArm.RIGHT; }
        @Override public Inventory getInventory() { return slots; }
        @Override public float getAttackStrengthScale(float partial) { return .55f; }
        @Override public ItemCooldowns getCooldowns() {
            return new ItemCooldowns() {
                @Override public float getCooldownPercent(ItemStack item, float partial) { return .375f; }
            };
        }
    }

    static Player player(Minecraft mc, boolean hurt) throws Exception {
        var p = Fonts.blank(Player.class);
        p.world = Fonts.blank(ClientLevel.class);
        Gui.set(p.world, "clientLevelData", new ClientLevel.ClientLevelData(Difficulty.NORMAL, hurt, false));
        p.hurt = hurt;
        p.slots = new Inventory(p, null);
        p.slots.setSelectedSlot(3);
        p.food = new FoodData();
        p.food.setFoodLevel(hurt ? 5 : 15);
        p.food.setSaturation(hurt ? 0 : 1);
        p.experienceLevel = 42;
        p.experienceProgress = .375f;
        p.effects = List.of();
        mc.gameRenderer.mainCamera().setEntity(p);
        mc.player = p;
        mc.level = p.world;
        return p;
    }

    static void section(net.minecraft.client.gui.Hud hud, String key, GuiGraphicsExtractor g) throws Exception {
        time((Minecraft)Gui.get(hud, "minecraft"));
        Gui.call(hud, key, new Class<?>[]{GuiGraphicsExtractor.class}, g);
    }

    // 26.4 는 하트가 깜박일 때를 그릴 때가 아니라 틱에서 정한다 (Hud.tick -> tickPlayerHealth)
    static void health(net.minecraft.client.gui.Hud hud, GuiGraphicsExtractor g) throws Exception {
        Gui.call(hud, "tickPlayerHealth", new Class<?>[0]);
        Gui.call(hud, "extractPlayerHealth", new Class<?>[]{GuiGraphicsExtractor.class}, g);
    }

    static void score(Minecraft mc, GuiGraphicsExtractor g) throws Exception {
        var hud = Fonts.blank(net.minecraft.client.gui.Hud.class);
        Gui.set(hud, "minecraft", mc);
        Gui.option(mc, "backgroundForChatOnly", true);
        var board = new Scoreboard();
        var obj = board.addObjective("points", ObjectiveCriteria.DUMMY, Component.literal("Points"), ObjectiveCriteria.RenderType.INTEGER, false, null);
        String[] names = {"Bob", "amy", "Zed", "Anna", "#hide"};
        int[] scores = {8, 8, -13, 15, 77};
        for (int i = 0; i < scores.length; i++)
            board.getOrCreatePlayerScore(ScoreHolder.forNameOnly(names[i]), obj).set(scores[i]);
        g.nextStratum();
        Gui.call(hud, "displayScoreboardSidebar", new Class<?>[]{GuiGraphicsExtractor.class, Objective.class}, g, obj);
    }

    static void chat(Minecraft mc, GuiGraphicsExtractor g) throws Exception {
        Gui.option(mc, "chatColors", true);
        Gui.option(mc, "chatOpacity", .625);
        Gui.option(mc, "chatWidth", .2);
        Gui.option(mc, "chatScale", .75);
        Gui.option(mc, "chatLineSpacing", .25);
        Gui.option(mc, "chatHeightUnfocused", ChatComponent.defaultUnfocusedPct());
        Gui.option(mc, "textBackgroundOpacity", .5);
        Gui.set(mc.gui, "chatListener", new ChatListener(mc));
        var chat = Fonts.blank(ChatComponent.class);
        Gui.set(chat, "minecraft", mc);
        Gui.set(chat, "trimmedMessages", new java.util.ArrayList<GuiMessage.Line>());
        for (var message : List.of(
            new GuiMessage(0, Component.literal("Old note"), null, GuiMessageSource.SYSTEM_SERVER, GuiMessageTag.system()),
            new GuiMessage(162, Component.literal("One two three four five six seven eight nine ten"), null, GuiMessageSource.PLAYER, GuiMessageTag.chatModified("Original")),
            new GuiMessage(188, Component.literal("Last!"), null, GuiMessageSource.PLAYER, null)))
            Gui.call(chat, "addMessageToDisplayQueue", new Class<?>[]{GuiMessage.class}, message);
        g.nextStratum();
        g.extractWithoutMouse(() -> chat.extractRenderState(g, mc.font, 188, ChatComponent.DisplayMode.BACKGROUND, false));
    }

    @SuppressWarnings("unchecked")
    static void draw(Minecraft mc, GuiGraphicsExtractor g, String name) throws Exception {
        boolean hurt = name.equals("hurt"), boss = name.equals("boss");
        int ticks = hurt ? 46 : boss ? 94 : 6;
        var p = player(mc, hurt);
        if (hurt) p.effects = List.of(new MobEffectInstance(MobEffects.POISON, 77), new MobEffectInstance(MobEffects.HUNGER, 260),
            new MobEffectInstance(MobEffects.SPEED, 120, 0, true, true));
        if (boss) p.effects = List.of(new MobEffectInstance(MobEffects.WITHER, 50), new MobEffectInstance(MobEffects.REGENERATION, 80));
        var debug = Fonts.blank(DebugScreenEntryList.class);
        Gui.set(debug, "currentlyEnabled", List.of());
        Gui.set(mc, "debugEntries", debug);
        mc.gameMode = new MultiPlayerGameMode(mc, null);
        mc.options.setCameraType(CameraType.FIRST_PERSON);
        Gui.option(mc, "backgroundForChatOnly", true);
        Gui.option(mc, "attackIndicator", hurt ? AttackIndicatorStatus.CROSSHAIR : boss ? AttackIndicatorStatus.HOTBAR : AttackIndicatorStatus.OFF);
        var hud = Fonts.blank(net.minecraft.client.gui.Hud.class);
        Gui.set(hud, "minecraft", mc);
        Gui.set(hud, "healthExtractionRandom", RandomSource.create(0));
        Gui.set(hud, "tickCount", ticks);
        hud.resetTitleTimes();
        hud.setTitle(Component.literal("Hello!"));
        hud.setSubtitle(Component.literal("Test"));
        hud.setOverlayMessage(Component.literal("Ready"), hurt || boss);
        Gui.set(hud, "titleTime", (int)Gui.get(hud, "titleTime") - ticks);
        Gui.set(hud, "overlayMessageTime", (int)Gui.get(hud, "overlayMessageTime") - ticks);
        section(hud, "extractCrosshair", g);
        g.nextStratum();
        // extractHotbarAndDecorations 의 차례. 26.4 는 칸 줄을 맨 뒤에 그린다
        health(hud, g);
        new ExperienceBar(mc).extractBackground(g);
        ContextualBar.extractExperienceLevel(g, mc.font, p.experienceLevel);
        section(hud, "extractItemHotbar", g);
        section(hud, "extractEffects", g);
        if (boss) {
            var bars = new BossHealthOverlay(mc);
            var map = (Map<UUID, LerpingBossEvent>)Gui.get(bars, "events");
            UUID a = new UUID(0, 1), b = new UUID(0, 2);
            map.put(a, new LerpingBossEvent(a, Component.literal("King"), .625f, BossBarColor.PURPLE, BossBarOverlay.NOTCHED_10, false, false, false));
            map.put(b, new LerpingBossEvent(b, Component.literal("Queen"), .375f, BossBarColor.BLUE, BossBarOverlay.PROGRESS, false, false, false));
            bars.extractRenderState(g);
        }
        section(hud, "extractSleepOverlay", g);
        section(hud, "extractOverlayMessage", g);
        section(hud, "extractTitle", g);
    }

    public static void main(String[] args) throws Exception {
        SharedConstants.tryDetectVersion();
        Bootstrap.bootStrap();
        var b = new StringBuilder("""
            // dev/tools/oracle.sh Hud src/hud_data.cpp
            #include "hud.h"
            namespace mc {
            HudInput::Effect HudInput::effect(const std::string& id, int duration, bool ambient, bool showIcon) {
            """);
        for (var e : BuiltInRegistries.MOB_EFFECT) {
            b.append("    if (id == \"").append(BuiltInRegistries.MOB_EFFECT.getKey(e))
                .append("\") return {id, duration, ").append(e.getColor()).append(", ").append(e.isBeneficial())
                .append(", ambient, showIcon};\n");
        }
        b.append("    return {id, duration, 0, false, ambient, showIcon};\n}\n}  // namespace mc\n");
        Files.writeString(Path.of(args[0]), b.toString());
    }

    static class Listener extends SoundManager {
        Listener() { super(null); }
        @Override public ListenerTransform getListenerTransform() { return ListenerTransform.INITIAL; }
    }
    static class Equipped extends Player {
        ItemStack pumpkin;
        @Override public ItemStack getItemBySlot(net.minecraft.world.entity.EquipmentSlot slot) {
            return slot == net.minecraft.world.entity.EquipmentSlot.HEAD ? pumpkin : ItemStack.EMPTY;
        }
        @Override public int getTicksFrozen() { return 0; }
        @Override public boolean isScoping() { return false; }
        @Override public float getEffectBlendFactor(Holder<MobEffect> effect, float partial) { return .5f; }
    }
    static void gear(Minecraft mc, GuiGraphicsExtractor g, net.minecraft.client.gui.Hud hud) throws Exception {
        Gui.option(mc, "vignette", false);
        mc.options.setCameraType(CameraType.FIRST_PERSON);
        var equipped = Fonts.blank(Equipped.class);
        var slot = net.minecraft.world.entity.EquipmentSlot.HEAD;
        equipped.pumpkin = new ItemStack(Holder.direct(net.minecraft.world.item.Items.CARVED_PUMPKIN));
        equipped.pumpkin.set(net.minecraft.core.component.DataComponents.EQUIPPABLE,
            net.minecraft.world.item.equipment.Equippable.builder(slot).setCameraOverlay(Gui.id("misc/pumpkinblur")).build());
        equipped.oPortalEffectIntensity = .25f;
        equipped.portalEffectIntensity = .75f;
        mc.player = equipped;
        // 차원문 파티클의 아틀라스 자리만 고정한다.
        var texture = mc.getAtlasManager().getAtlasOrThrow(net.minecraft.data.AtlasIds.BLOCKS).location();
        var sprite = Fonts.blank(net.minecraft.client.renderer.texture.TextureAtlasSprite.class);
        Gui.set(sprite, "atlasLocation", texture);
        Gui.set(sprite, "u0", .125f);
        Gui.set(sprite, "u1", .25f);
        Gui.set(sprite, "v0", .5f);
        Gui.set(sprite, "v1", .625f);
        Fonts.texture(mc.getTextureManager(), texture, Gui.texture("minecraft:blocks"));
        var models = Fonts.blank(net.minecraft.client.resources.model.ModelManager.class);
        var blockModels = new net.minecraft.client.renderer.block.BlockStateModelSet(Map.of(), null) {
            @Override public net.minecraft.client.resources.model.sprite.Material.Baked getParticleMaterial(net.minecraft.world.level.block.state.BlockState state) {
                return new net.minecraft.client.resources.model.sprite.Material.Baked(sprite, false);
            }
        };
        Gui.set(models, "blockStateModelSet", blockModels);
        Gui.set(mc, "modelManager", models);
        section(hud, "extractCameraOverlays", g);
    }
    static void scroll(Minecraft mc, GuiGraphicsExtractor g) throws Exception {
        Gui.option(mc, "chatColors", true);
        Gui.option(mc, "chatOpacity", 1.0);
        Gui.option(mc, "chatWidth", 1.0);
        Gui.option(mc, "chatScale", 1.0);
        Gui.option(mc, "chatLineSpacing", 0.0);
        Gui.option(mc, "chatHeightFocused", .2);
        Gui.option(mc, "textBackgroundOpacity", .5);
        Gui.set(mc.gui, "chatListener", new ChatListener(mc));
        Gui.set(mc.gui, "screen", Fonts.blank(net.minecraft.client.gui.screens.ChatScreen.class));
        try {
            var chat = Fonts.blank(ChatComponent.class);
            Gui.set(chat, "minecraft", mc);
            Gui.set(chat, "trimmedMessages", new java.util.ArrayList<GuiMessage.Line>());
            for (int i = 0; i < 13; i++) {
                if (i == 12) chat.scrollChat(2);
                var message = new GuiMessage(0, Component.literal("Line " + i), null, GuiMessageSource.PLAYER,
                    i == 9 ? GuiMessageTag.chatModified("Original") : null);
                Gui.call(chat, "addMessageToDisplayQueue", new Class<?>[]{GuiMessage.class}, message);
            }
            g.nextStratum();
            Gui.set(g, "mouseX", mc.font.width("Line 9") + 9);
            Gui.set(g, "mouseY", g.guiHeight() - 47);
            chat.extractRenderState(g, mc.font, 350, ChatComponent.DisplayMode.FOREGROUND, false);
        } finally {
            Gui.set(mc.gui, "screen", null);
        }
    }
    static class Mount extends Player {
        @Override public float getHealth() { return 23; }
        @Override public double getAttributeValue(Holder<Attribute> attribute) { return 26; }
    }
    static class Rider extends Player {
        Mount mount;
        int cooldown;
        @Override public Mount getVehicle() { return mount; }
        @Override public float getJumpRidingScale() { return .625f; }
        @Override public net.minecraft.world.entity.PlayerRideableJumping jumpableVehicle() {
            return new net.minecraft.world.entity.PlayerRideableJumping() {
                public void onPlayerJump(int n) {}
                public boolean canJump() { return true; }
                public void handleStartJump(int n) {}
                public void handleStopJump() {}
                public int getJumpCooldown() { return cooldown; }
            };
        }
    }
    static class SlotKey extends net.minecraft.client.KeyMapping {
        SlotKey() { super("test", 0, null); }
        @Override public Component getTranslatedKeyMessage() { return Component.literal("9"); }
    }
    static class Waypoints extends net.minecraft.client.resources.WaypointStyleManager {
        void load(Minecraft mc) throws Exception {
            var manager = (net.minecraft.server.packs.resources.ResourceManager)Gui.get(mc.getTextureManager(), "resourceManager");
            var profiler = net.minecraft.util.profiling.Profiler.get();
            apply(prepare(manager, profiler), manager, profiler);
        }
    }

    @SuppressWarnings("unchecked")
    static void extra(Minecraft mc, GuiGraphicsExtractor g, String name) throws Exception {
        var p = player(mc, false);
        var hud = Fonts.blank(net.minecraft.client.gui.Hud.class);
        Gui.set(hud, "minecraft", mc);
        Gui.option(mc, "backgroundForChatOnly", true);
        if (name.equals("gear")) {
            gear(mc, g, hud);
        } else if (name.equals("scroll")) {
            scroll(mc, g);
        } else if (name.equals("held")) {
            var stack = new ItemStack(Holder.direct(net.minecraft.world.item.Items.IRON_SWORD));
            stack.set(net.minecraft.core.component.DataComponents.CUSTOM_NAME, Component.literal("Bright"));
            stack.set(net.minecraft.core.component.DataComponents.RARITY, net.minecraft.world.item.Rarity.RARE);
            Gui.set(hud, "lastToolHighlight", stack);
            Gui.set(hud, "toolHighlightTimer", 6);
            Gui.option(mc, "backgroundForChatOnly", false);
            Gui.option(mc, "textBackgroundOpacity", .5);
            mc.gameMode = new MultiPlayerGameMode(mc, null);
            g.nextStratum();
            Gui.call(hud, "extractSelectedItemName", new Class<?>[]{GuiGraphicsExtractor.class}, g);
        } else if (name.equals("camera")) {
            hud.vignetteBrightness = 1;
            Gui.call(hud, "extractVignette", new Class<?>[]{GuiGraphicsExtractor.class, net.minecraft.world.entity.Entity.class}, g, null);
            Class<?>[] pair = {GuiGraphicsExtractor.class, float.class};
            Gui.call(hud, "extractSpyglassOverlay", pair, g, .5625f);
            Gui.call(hud, "extractTextureOverlay", new Class<?>[]{GuiGraphicsExtractor.class, net.minecraft.resources.Identifier.class, float.class},
                g, Gui.id("textures/misc/powder_snow_outline.png"), .4375f);
            Gui.call(hud, "extractConfusionOverlay", pair, g, .375f);
        } else if (name.equals("jump")) {
            var rider = Fonts.blank(Rider.class);
            rider.world = p.world;
            rider.effects = List.of();
            rider.mount = Fonts.blank(Mount.class);
            mc.player = rider;
            mc.gameRenderer.mainCamera().setEntity(rider);
            Gui.set(hud, "healthExtractionRandom", RandomSource.create(0));
            g.nextStratum();
            health(hud, g);
            Gui.call(hud, "extractVehicleHealth", new Class<?>[]{GuiGraphicsExtractor.class}, g);
            var bar = new net.minecraft.client.gui.contextualbar.JumpableVehicleBar(mc);
            bar.extractBackground(g);
            g.nextStratum();
            rider.cooldown = 5;
            bar.extractBackground(g);
        } else if (name.equals("blink")) {
            Gui.set(hud, "healthExtractionRandom", RandomSource.create(0));
            var clock = (TimeSource.NanoTimeSource)Fonts.field(Util.class, "timeSource").get(null);
            try {
                for (int tick : new int[]{0, 1, 4, 5, 8, 26}) {
                    Util.setTimeSource(TimeSource.constant((2000L + tick * 50L) * 1000000L));
                    Gui.set(hud, "tickCount", tick);
                    p.damageCooldownTime = tick == 0 ? 0 : 8;
                    p.hurt = tick > 0 && tick < 5;
                    g.nextStratum();
                    health(hud, g);
                }
            } finally {
                Util.setTimeSource(clock);
            }
        } else if (name.equals("spectator")) {
            var connection = Fonts.blank(ClientPacketListener.class);
            Fonts.field(LocalPlayer.class, "connection").set(p, connection);
            Gui.set(p.world, "connection", connection);
            Gui.set(connection, "scoreboard", new Scoreboard());
            Gui.set(connection, "listedPlayers", java.util.Set.of());
            var keys = new net.minecraft.client.KeyMapping[9];
            keys[8] = Fonts.blank(SlotKey.class);
            Gui.set(mc.options, "keyHotbarSlots", keys);
            var spectator = new net.minecraft.client.gui.components.spectator.SpectatorGui(mc);
            var clock = (TimeSource.NanoTimeSource)Fonts.field(Util.class, "timeSource").get(null);
            try {
                Util.setTimeSource(TimeSource.constant(0));
                spectator.onHotbarSelected(0);
                spectator.onHotbarSelected(8);
                Util.setTimeSource(TimeSource.constant(3750000000L));
                g.nextStratum();
                spectator.extractRenderState(g);
            } finally {
                Util.setTimeSource(clock);
            }
        } else if (name.equals("locator")) {
            var connection = Fonts.blank(ClientPacketListener.class);
            Fonts.field(LocalPlayer.class, "connection").set(p, connection);
            var manager = new net.minecraft.client.waypoints.ClientWaypointManager();
            Gui.set(connection, "waypointManager", manager);
            var icon = new net.minecraft.world.waypoints.Waypoint.Icon();
            manager.trackWaypoint(net.minecraft.world.waypoints.TrackedWaypoint.setAzimuth(new UUID(0, 0x123456), icon, .5f));
            var styles = new Waypoints();
            styles.load(mc);
            Gui.set(hud, "waypointStyles", styles);
            Gui.set(mc.gui, "hud", hud);
            var bar = new net.minecraft.client.gui.contextualbar.LocatorBar(mc);
            Gui.set(mc.gameRenderer.mainCamera(), "xRot", 90f);
            g.nextStratum();
            time(mc);
            bar.extractBackground(g);
            bar.extractRenderState(g);
            Gui.set(mc.gameRenderer.mainCamera(), "xRot", 0f);
        } else if (name.equals("tab")) {
            var connection = Fonts.blank(ClientPacketListener.class);
            Fonts.field(LocalPlayer.class, "connection").set(p, connection);
            Gui.set(p.world, "connection", connection);
            var board = new net.minecraft.world.scores.Scoreboard();
            Gui.set(connection, "scoreboard", board);
            var listed = new java.util.LinkedHashSet<PlayerInfo>();
            Gui.set(connection, "listedPlayers", listed);
            var tab = new PlayerTabOverlay(mc, hud);
            tab.setHeader(Component.literal("Scores\nRound 1"));
            tab.setFooter(Component.literal("Finish"));
            for (int i = 0; i < 22; ++i) {
                var player = new PlayerInfo(new GameProfile(new UUID(0, i + 1), "P" + i), false);
                player.setTabListOrder(i % 3);
                Gui.set(player, "latency", i * 55 - 1);
                if (i == 2) Gui.set(player, "gameMode", net.minecraft.world.level.GameType.SPECTATOR);
                listed.add(player);
            }
            for (var type : net.minecraft.world.scores.criteria.ObjectiveCriteria.RenderType.values()) {
                boolean hearts = type == net.minecraft.world.scores.criteria.ObjectiveCriteria.RenderType.HEARTS;
                if (hearts) listed.removeIf(info -> info.getProfile().id().getLeastSignificantBits() > 5);
                var objective = board.addObjective(type.name(), net.minecraft.world.scores.criteria.ObjectiveCriteria.DUMMY,
                    Component.literal("Score"), type, false, null);
                int i = 0;
                for (var player : listed) {
                    board.getOrCreatePlayerScore(net.minecraft.world.scores.ScoreHolder.fromGameProfile(player.getProfile()), objective)
                        .set(hearts ? new int[]{19, 27, 0, 7, 64}[i] : 73 - i * 7);
                    ++i;
                }
                g.nextStratum();
                Gui.call(tab, "extractContents", new Class<?>[]{GuiGraphicsExtractor.class, int.class, Scoreboard.class, Objective.class}, g, g.guiWidth(), board, objective);
            }
        } else if (name.equals("subtitles")) {
            Gui.set(mc, "soundManager", Fonts.blank(Listener.class));
            Gui.option(mc, "showSubtitles", true);
            Gui.option(mc, "notificationDisplayTime", 1.0);
            var overlay = new SubtitleOverlay(mc);
            Gui.set(overlay, "isListening", true);
            var subtitles = (List<Object>)Gui.get(overlay, "subtitles");
            var ctor = Class.forName(SubtitleOverlay.class.getName() + "$Subtitle")
                .getDeclaredConstructor(Component.class, float.class, Vec3.class, boolean.class);
            ctor.setAccessible(true);
            // 페이드 계산 중에도 시계가 움직이지 않게 한다.
            var clock = (TimeSource.NanoTimeSource)Fonts.field(Util.class, "timeSource").get(null);
            try {
                Util.setTimeSource(TimeSource.constant(0));
                subtitles.add(ctor.newInstance(Component.literal("Rain"), 10f, new Vec3(4, 0, 3), true));
                subtitles.add(ctor.newInstance(Component.literal("Splash"), 10f, new Vec3(-3, 0, 1), false));
                subtitles.add(ctor.newInstance(Component.literal("Bell"), 10f, new Vec3(0, 0, -6), false));
                Util.setTimeSource(TimeSource.constant(1750000000L));
                overlay.extractRenderState(g);
            } finally {
                Util.setTimeSource(clock);
            }
        } else throw new IllegalArgumentException(name);
    }
}
