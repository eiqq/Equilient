// dev/tools/oracle.sh Overlays --tables
// dev/tools/oracle.sh Overlays dev/packs.txt build/overlays/oracle.tsv
import java.io.*;
import net.minecraft.world.item.ItemDisplayContext;
import net.minecraft.advancements.*;
import net.minecraft.network.protocol.game.*;
import net.minecraft.network.RegistryFriendlyByteBuf;
import net.minecraft.client.gui.components.DebugScreenOverlay;
import net.minecraft.client.multiplayer.*;
import net.minecraft.world.item.ItemStack;
import net.minecraft.world.item.ItemStackTemplate;
import net.minecraft.world.item.Items;
import net.minecraft.client.gui.screens.Screen;
import java.nio.file.*;
import java.util.*;
import net.minecraft.SharedConstants;
import net.minecraft.server.Bootstrap;
import net.minecraft.client.*;
import net.minecraft.client.core.registries.BuiltInClientRegistries;
import net.minecraft.client.gui.GuiGraphicsExtractor;
import net.minecraft.client.gui.components.debug.*;
import net.minecraft.client.gui.components.debugchart.*;
import net.minecraft.client.gui.components.toasts.*;
import net.minecraft.client.gui.screens.LoadingOverlay;
import net.minecraft.client.gui.screens.debug.*;
import net.minecraft.client.input.*;
import net.minecraft.client.renderer.*;
import net.minecraft.client.renderer.state.gui.GuiRenderState;
import net.minecraft.client.renderer.texture.*;
import net.minecraft.client.resources.language.ClientLanguage;
import net.minecraft.client.resources.metadata.gui.GuiMetadataSection;
import net.minecraft.client.resources.model.sprite.AtlasManager;
import net.minecraft.core.registries.BuiltInRegistries;
import net.minecraft.data.AtlasIds;
import net.minecraft.locale.Language;
import net.minecraft.network.chat.Component;
import net.minecraft.network.chat.contents.TranslatableContents;
import net.minecraft.util.TimeSource;
import net.minecraft.util.Util;
import net.minecraft.util.debugchart.*;

public class Overlays {
    static List<net.minecraft.resources.ResourceKey<DebugScreenEntry>> entries() {
        return BuiltInClientRegistries.DEBUG_SCREEN_ENTRY.registryKeySet().stream().sorted(Comparator.comparing(k -> k.identifier())).toList();
    }
    static void tables() throws Exception {
        try (var out = Files.newBufferedWriter(Path.of("data/debug_entries.tsv"))) {
            out.write(SharedConstants.getCurrentVersion().dataVersion().version() + "\t" +
                BuiltInRegistries.DEBUG_SUBSCRIPTION.getId(RemoteDebugSampleType.TICK_TIME.subscription()) + "\n");
            for (var id : entries()) {
                var value = BuiltInClientRegistries.DEBUG_SCREEN_ENTRY.getValueOrThrow(id);
                out.write(id.identifier().getPath() + "\t" + (int)value.category().sortKey() + "\t" + (value.isAllowed(true) ? 1 : 0));
                for (var profile : DebugScreenProfile.values()) {
                    var status = DebugScreenEntries.PROFILES.get(profile).get(id);
                    out.write("\t" + (status == null ? "-" : status.getSerializedName()));
                }
                out.write("\n");
            }
        }
        try (var out = Files.newBufferedWriter(Path.of("data/debug_music.tsv"))) {
            out.write(Fonts.field(NowPlayingToast.class, "TEXT_COLOR").get(null) + "\n");
            for (int i=0; i<360; ++i) out.write(net.minecraft.client.color.ColorLerper.getLerpedColor(net.minecraft.client.color.ColorLerper.Type.MUSIC_NOTE, i) + "\n");
        }
        var text = new StringBuilder();
        var type = Class.forName("net.minecraft.client.gui.screens.debug.GameModeSwitcherScreen$GameModeIcon");
        for (Object icon : type.getEnumConstants()) {
            var stack = (net.minecraft.world.item.ItemStack)Gui.get(icon, "renderStack");
            var label = (Component)Gui.get(icon, "name");
            text.append(((net.minecraft.world.level.GameType)Gui.get(icon,"mode")).getId()).append('\t')
                .append(BuiltInRegistries.ITEM.getKey(stack.getItem())).append('\t')
                .append(((TranslatableContents)label.getContents()).getKey()).append('\n');
        }
        net.minecraft.server.commands.VersionCommand.dumpVersion(msg -> {
            var c = (TranslatableContents)msg.getContents();
            text.append(c.getKey());
            for (var a : c.getArgs()) text.append('\t').append(a instanceof Component t ? t.getString() : a.toString());
            text.append('\n');
        });
        Files.writeString(Path.of("data/debug_keys.tsv"), text);
    }
    public static void main(String[] args) throws Exception {
        SharedConstants.tryDetectVersion();
        Bootstrap.bootStrap();
        var lookup = net.minecraft.data.registries.VanillaRegistries.createWorldLookup();
        BuiltInRegistries.DATA_COMPONENT_INITIALIZERS.build(lookup).forEach(net.minecraft.core.component.DataComponentInitializers.PendingComponents::apply);
        BuiltInClientRegistries.bootStrap();
        if (args[0].equals("--tables")) tables(); else run(args);
        System.exit(0);
    }
    static class Entries extends DebugScreenEntryList {
        Entries() { super(new File("build/overlays/oracle-profile"), null); }
        @Override public void load() { loadProfile(DebugScreenProfile.DEFAULT); }
        @Override public void save() {}
    }
    static void profiles(BufferedWriter out, Minecraft mc) throws Exception {
        // 실제 저장 코덱을 쓰되 실행 폴더의 사용자 프로필과 격리한다.
        var dir=Files.createTempDirectory(Path.of("build/overlays"), "profile-");
        var path=dir.resolve("debug-profile.json");
        try {
            var entries=new DebugScreenEntryList(dir.toFile(), null);
            for(int i=0;i<3;++i) {
                if(i==1) entries.loadProfile(DebugScreenProfile.PERFORMANCE);
                if(i==2) {
                    entries.setStatus(DebugScreenEntries.ENTITY_HITBOXES, DebugScreenEntryStatus.ALWAYS_ON);
                    entries.setStatus(DebugScreenEntries.FPS, DebugScreenEntryStatus.NEVER);
                    entries.setStatus(DebugScreenEntries.BIOME, DebugScreenEntryStatus.IN_OVERLAY);
                }
                entries.save();
                var row=new StringBuilder("R\t"+i+"\t"+Files.readString(path));
                for(boolean reduced:new boolean[]{false,true}) {
                    Gui.option(mc,"reducedDebugInfo",reduced);
                    for(boolean overlay:new boolean[]{false,true}) {
                        entries.setOverlayVisible(overlay);
                        entries.rebuildCurrentList();
                        row.append('\t');
                        for(var id:entries())
                            row.append(entries.isCurrentlyEnabled(id)?'1':'0');
                    }
                }
                out.append(row).append('\n');
            }
        } finally {
            Gui.option(mc,"reducedDebugInfo",false);
            Files.deleteIfExists(path);
            Files.delete(dir);
        }
    }
    static class TargetWorld extends ClientLevel {
        TargetWorld() { super(null,null,null,null,0,0,null,0); }
        @Override public net.minecraft.world.level.block.state.BlockState getBlockState(net.minecraft.core.BlockPos p) {
            return net.minecraft.world.level.block.Blocks.OAK_STAIRS.defaultBlockState();
        }
        @Override public net.minecraft.world.level.material.FluidState getFluidState(net.minecraft.core.BlockPos p) {
            return net.minecraft.world.level.material.Fluids.WATER.getFlowing(6);
        }
    }
    static class CameraPlayer extends Menus.Player {
        @Override public net.minecraft.world.phys.HitResult pick(double range,float a,boolean fluid) {
            var p=new net.minecraft.core.BlockPos(43,68,fluid ? -1 : -2);
            return new net.minecraft.world.phys.BlockHitResult(net.minecraft.world.phys.Vec3.atCenterOf(p),net.minecraft.core.Direction.UP,p,false);
        }
    }
    static class Models extends net.minecraft.client.renderer.item.ItemModelResolver {
        Models() { super(null); }
        @Override public void appendItemLayers(net.minecraft.client.renderer.item.ItemStackRenderState state, ItemStack item,
            ItemDisplayContext context, net.minecraft.world.level.Level level, net.minecraft.world.entity.ItemOwner owner, int seed) {
            Menus.events.add("I" + BuiltInRegistries.ITEM.getKey(item.getItem()));
        }
    }
    static class Reload implements net.minecraft.server.packs.resources.ReloadInstance {
        final java.util.concurrent.CompletableFuture<Void> task = new java.util.concurrent.CompletableFuture<>();
        public java.util.concurrent.CompletableFuture<?> done() { return task; }
        public float getActualProgress() { return .8125f; }
    }
    static class Song extends net.minecraft.client.sounds.MusicManager {
        Song() { super(null); }
        public String getCurrentMusicTranslationKey() { return "music/game/calm1"; }
    }
    static class Narrator extends Menus.Silent {
        public void saySystemQueued(Component message) {}
    }
    static void hotkey(Minecraft mc,int code) throws Exception {
        var kb = new KeyboardHandler(mc) {
            @Override public void setClipboard(String s) { Menus.events.add("copy="+s); }
        };
        var handle=KeyboardHandler.class.getDeclaredMethod("handleDebugKeys",KeyEvent.class);
        handle.setAccessible(true);
        boolean handled = (boolean)handle.invoke(kb,new KeyEvent(code,0,0,false));
        Menus.events.add("handled="+handled);
        Fonts.field(KeyboardHandler.class,"usedDebugKeyAsModifier").set(kb,handled);
        kb.keyPress(dummy,0,new KeyEvent(60,0,0,false));
    }
    static void inspect(Minecraft mc) throws Exception {
        var handler=new DebugQueryHandler(Menus.connection);
        Fonts.field(ClientPacketListener.class,"debugQueryHandler").set(Menus.connection,handler);
        var target=Fonts.blank(CameraPlayer.class);
        target.setId(951);
        var entity=net.minecraft.world.entity.Entity.class;
        Fonts.field(entity,"type").set(target,BuiltInRegistries.ENTITY_TYPE.getValue(Gui.id("pig")));
        Fonts.field(entity,"position").set(target,new net.minecraft.world.phys.Vec3(-18.375,72.125,544.625));
        mc.hitResult=new net.minecraft.world.phys.EntityHitResult(target);
        hotkey(mc,12);
        mc.hitResult=null;
        var tag=new net.minecraft.nbt.CompoundTag();
        tag.putString("UUID","ignore");
        tag.putInt("Pos",47);
        tag.putBoolean("NoAI",true);
        tag.putString("CustomName","Test Pig");
        var buf = new RegistryFriendlyByteBuf(io.netty.buffer.Unpooled.buffer(), Menus.registries);
        try {
            ClientboundTagQueryPacket.STREAM_CODEC.encode(buf,new ClientboundTagQueryPacket(0,tag));
            input=io.netty.buffer.ByteBufUtil.hexDump(buf);
            var packet=ClientboundTagQueryPacket.STREAM_CODEC.decode(buf);
            if(!handler.handleResponse(packet.getTransactionId(),packet.getTag())) throw new AssertionError("tag query");
        } finally { buf.release(); }
    }
    static void time(long millis) { Util.setTimeSource(TimeSource.constant(millis * 1000000L)); }
    static GuiGraphicsExtractor blank(Minecraft mc) { return new GuiGraphicsExtractor(mc,new GuiRenderState(),0,0); }
    static void prepare(Minecraft mc) throws Exception {
        Menus.prepare(mc);
        Gui.set(mc.getWindow(),"handle",dummy);
        mc.level = ((Menus.Player)mc.player).world;
        Gui.set(mc.level, "tickRateManager", new net.minecraft.world.TickRateManager());
        Gui.set(mc,"launchedVersion",net.minecraft.SharedConstants.getCurrentVersion().name());
        Gui.set(mc,"gpuUtilization",105.3);
        Gui.set(mc,"gameLoadFinished",true);
        Gui.set(mc,"itemModelResolver",new Models());
        Gui.set(mc,"musicManager",Fonts.blank(Song.class));
        Gui.set(mc,"narrator",Fonts.blank(Narrator.class));
        Fonts.field(net.minecraft.client.player.LocalPlayer.class,"permissions").set(mc.player, net.minecraft.server.permissions.PermissionSet.ALL_PERMISSIONS);
        var light = Fonts.blank(Lightmap.class);
        Gui.set(light,"textureView",Gui.texture("minecraft:debug/lightmap"));
        Gui.set(mc.gameRenderer,"lightmap",light);
        Gui.option(mc,"reducedDebugInfo",false);
        Gui.option(mc,"forceUnicodeFont",false);
        Gui.option(mc,"notificationDisplayTime",1.0);
        Gui.option(mc,"framerateLimit",120);
        Gui.set(mc,"framerateLimitTracker",new com.mojang.blaze3d.platform.FramerateLimitTracker(mc.options,mc) {
            public int getFramerateLimit() { return 260; }
        });
        var surface = com.mojang.renderpearl.api.device.GpuSurface.class;
        Gui.set(mc,"windowSurface",java.lang.reflect.Proxy.newProxyInstance(surface.getClassLoader(),new Class<?>[]{surface},
            (proxy,method,args) -> Optional.empty()));
        Gui.set(mc.options,"debugGuiScale",new OptionInstance<Integer>("options.guiScale",
            OptionInstance.cachedConstantTooltip(Component.translatable("options.debugGuiScale.tooltip")),
            (caption,value) -> value < 0 ? Component.translatable("options.debugGuiScale.unchanged")
                : value == 0 ? Component.translatable("options.guiScale.auto") : Component.literal(value.toString()),
            new OptionInstance.ClampingLazyMaxIntRange(-1, () -> mc.getWindow().calculateScale(0,false), 2147483646),0,v->{}));
        for (var line:Files.readAllLines(Path.of("data/lobby_keys.tsv"))) {
            if (!line.startsWith("key.debug.")) continue;
            var r=line.split("\t");
            var s=r[0].substring(10);
            String f=switch(s) {
                case "profilingChart" -> "PofilingChart";
                case "improvedTransparency" -> "SwitchTranslucencyMode";
                default -> Character.toUpperCase(s.charAt(0))+s.substring(1);
            };
            Gui.set(mc.options,"keyDebug"+f,new KeyMapping(r[0],Integer.parseInt(r[4]),KeyMapping.Category.DEBUG));
        }
        Menus.registries = new net.minecraft.core.RegistryAccess.ImmutableRegistryAccess(List.of(BuiltInRegistries.DEBUG_SUBSCRIPTION,
            BuiltInRegistries.RECIPE_DISPLAY,BuiltInRegistries.RECIPE_BOOK_CATEGORY,BuiltInRegistries.SLOT_DISPLAY,
            BuiltInRegistries.ITEM,BuiltInRegistries.DATA_COMPONENT_TYPE)).freeze();
    }
    static String input = "-";
    static void advancement(Minecraft mc) throws Exception {
        var icon = new ItemStackTemplate(Items.DIAMOND,net.minecraft.core.component.DataComponentPatch.EMPTY);
        var want = AdvancementRequirements.allOf(List.of("win"));
        var root = Advancement.Builder.advancement().requirements(want).rootDisplay(icon, Component.literal("A Great Big Multiplayer Challenge"),
                Component.literal("First"), Gui.id("gui/advancements/backgrounds/adventure"), AdvancementType.CHALLENGE,true,false,false).build(Gui.id("test/root"));
        var progress = new AdvancementProgress();
        progress.update(want);
        progress.grantProgress("win");
        var packet = new ClientboundUpdateAdvancementsPacket(false,List.of(new ClientboundUpdateAdvancementsPacket.PositionedAdvancement(root,0,0)),
            Set.of(),Map.of(root.id(),progress),true);
        var buf = new RegistryFriendlyByteBuf(io.netty.buffer.Unpooled.buffer(), Menus.registries);
        ClientboundUpdateAdvancementsPacket.STREAM_CODEC.encode(buf,packet);
        input = io.netty.buffer.ByteBufUtil.hexDump(buf);
        var world = mc.level;
        mc.level = null;
        new ClientAdvancements(mc,null).update(ClientboundUpdateAdvancementsPacket.STREAM_CODEC.decode(buf));
        mc.level = world;
        buf.release();
    }
    static void toast(Minecraft mc, GuiGraphicsExtractor g, String name) throws Exception {
        Gui.option(mc,"musicToast",name.equals("music") ? MusicToastDisplayState.PAUSE_AND_TOAST : MusicToastDisplayState.NEVER);
        var manager = new ToastManager(mc, mc.options);
        Fonts.field(net.minecraft.client.gui.Gui.class,"toastManager").set(mc.gui, manager);
        var id = SystemToast.SystemToastId.PACK_LOAD_FAILURE;
        if (name.equals("music")) {
            Fonts.field(NowPlayingToast.class,"musicNoteColorTick").setInt(null,0);
            manager.showNowPlayingToast();
            for (int t:new int[]{1000,1300,1600}) {
                time(t);
                Fonts.field(NowPlayingToast.class,"lastMusicNoteColorChange").setLong(null,0);
                manager.update();
            }
            manager.extractRenderState(g);
            return;
        } else if (name.equals("recipe")) {
            var log = new net.minecraft.world.item.crafting.display.SlotDisplay.ItemSlotDisplay(Items.OAK_LOG);
            var result = new net.minecraft.world.item.crafting.display.SlotDisplay.ItemSlotDisplay(Items.OAK_PLANKS);
            var table = new net.minecraft.world.item.crafting.display.SlotDisplay.ItemSlotDisplay(Items.CRAFTING_TABLE);
            var display = new net.minecraft.world.item.crafting.display.ShapelessCraftingRecipeDisplay(List.of(log),result,table);
            var recipe = new net.minecraft.world.item.crafting.display.RecipeDisplayEntry(
                new net.minecraft.world.item.crafting.display.RecipeDisplayId(106),display,OptionalInt.empty(),
                net.minecraft.world.item.crafting.RecipeBookCategories.CRAFTING_BUILDING_BLOCKS,Optional.empty());
            var packet = new ClientboundRecipeBookAddPacket(List.of(new ClientboundRecipeBookAddPacket.Entry(recipe,true,false)),true);
            var buf = new RegistryFriendlyByteBuf(io.netty.buffer.Unpooled.buffer(),Menus.registries);
            ClientboundRecipeBookAddPacket.STREAM_CODEC.encode(buf,packet);
            input = io.netty.buffer.ByteBufUtil.hexDump(buf);
            for (var entry:ClientboundRecipeBookAddPacket.STREAM_CODEC.decode(buf).entries())
                if (entry.notification()) RecipeToast.addOrUpdate(manager,entry.contents().display());
            buf.release();
        } else if (name.startsWith("challenge")) {
            advancement(mc);
            var c = RecipeToast.class.getDeclaredConstructor();
            c.setAccessible(true);
            var recipe = c.newInstance();
            Gui.call(recipe,"addItem",new Class<?>[]{ItemStack.class,ItemStack.class},new ItemStack(Items.CRAFTING_TABLE),new ItemStack(Items.STICK));
            manager.addToast(recipe);
        } else {
            SystemToast.add(manager,id,Component.literal("Pack"),Component.literal("A file"));
            manager.addToast(new TutorialToast(mc.font,TutorialToast.Icons.SOCIAL_INTERACTIONS,Component.literal("Friends"),
                Component.literal("A second line that wraps"),true,8000));
            SystemToast.onLowDiskSpace(mc);
            SystemToast.onFileDropFailure(mc,3);
            SystemToast.onPackCopyFailure(mc,"sample.zip");
        }
        time(1000); manager.update(); manager.update();
        time(1300); manager.update();
        if (!name.equals("slide")) {
            time(1600); manager.update();
            if (name.equals("replace")) SystemToast.addOrUpdate(manager,id,Component.literal("Reload"),null);
            time(switch(name){case "hide" -> 6600; case "challenge" -> 2930; case "challenge2" -> 3200; default -> 2017;});
            manager.update();
            if (name.equals("hide")) {time(7210); manager.update(); time(7510); manager.update();}
        }
        manager.extractRenderState(g);
    }
    static void loading(Minecraft mc, GuiGraphicsExtractor g, String name) throws Exception {
        boolean fade = !name.equals("start");
        Gui.option(mc,"darkMojangStudiosBackground",name.equals("dark"));
        var reload = new Reload();
        var overlay = new LoadingOverlay(mc,reload,error -> Menus.events.add("finished"),fade);
        mc.gui.setOverlay(overlay);
        time(2000);
        if (fade) {
            frame(mc,overlay,blank(mc));
            reload.task.complete(null);
            time(2233);
            overlay.tick();
            if (!name.equals("in")) {
                time(3000); overlay.tick();
                time(name.equals("bar") ? 3350 : name.equals("end") ? 5000 : 4412);
            }
        }
        frame(mc,overlay,g);
        Menus.events.add("progress=" + Float.floatToIntBits((float)Gui.get(overlay,"currentProgress")));
        if (!fade) {
            var v = mc.gameRenderer.gameRenderState().guiRenderState.clearColorOverride;
            Menus.events.add("clear="+Integer.toUnsignedString(net.minecraft.util.ARGB.colorFromVector4f(v)));
        }
        Menus.events.add("active="+(mc.gui.overlay()!=null));
    }
    // 26.4 는 진행 막대를 update 에서 흐른 시간만큼 옮긴다. 한 프레임 = 한 틱(realtimeDeltaTicks 1)
    static void frame(Minecraft mc,LoadingOverlay overlay,GuiGraphicsExtractor g) throws Exception {
        Fonts.clock(mc,0,0,1);
        overlay.update(mc.getDeltaTracker());
        if (mc.gui.overlay()!=null) overlay.extractRenderState(g);
    }
    static void draw(Minecraft mc,Screen s,GuiGraphicsExtractor g,int x,int y) throws Exception {
        Gui.set(g,"mouseX",x); Gui.set(g,"mouseY",y);
        Gui.draw(mc,s,g,0);
    }
    static void click(Screen s,int x,int y) {
        var e = new MouseButtonEvent(x,y,new MouseButtonInfo(1,0));
        s.mouseClicked(e,false); s.mouseReleased(e);
    }
    static void screen(Minecraft mc,GuiGraphicsExtractor g,String name) throws Exception {
        int w=g.guiWidth(),h=g.guiHeight();
        Screen s = Menus.screens.current = name.startsWith("mode") ? new GameModeSwitcherScreen() : new DebugOptionsScreen();
        s.init(w,h);
        int x=0,y=0;
        if (s instanceof GameModeSwitcherScreen) {
            x=w/2; y=h/2;
            if (name.equals("mode2")) {
                draw(mc,s,blank(mc),x,y);
                Gui.key(s,new KeyEvent(61,0,0,false));
                draw(mc,s,blank(mc),x,y);
                x+=45; y-=20;
                draw(mc,s,blank(mc),x,y);
                draw(mc,s,blank(mc),x,y);
            }
        } else if (name.equals("search")) {
            for(int c : "chunk".codePoints().toArray()) s.charTyped(new CharacterEvent(c));
            draw(mc,s,blank(mc),0,0);
            click(s,w/2+130,90);
        } else if(name.equals("profile")) {
            click(s,w/2-25,h-16);
            s.mouseScrolled(w/2,h/2,0,-4);
        }
        draw(mc,s,g,x,y);
        if (name.equals("mode2")) s.keyReleased(new KeyEvent(60,0,0,false));
        if (s instanceof DebugOptionsScreen) {
            Menus.events.add("profile="+mc.debugEntries.isUsingProfile(DebugScreenProfile.PERFORMANCE));
            Menus.events.add("status="+mc.debugEntries.getStatus(DebugScreenEntries.CHUNK_GENERATION_STATS).getSerializedName());
        }
        s.removed();
        Menus.screens.current = null;
    }
    static void debug(Minecraft mc,GuiGraphicsExtractor g,String name,DebugScreenOverlay debug) throws Exception {
        var reset=DebugScreenEntryList.class.getDeclaredMethod("resetStatuses",Map.class);
        reset.setAccessible(true);
        reset.invoke(mc.debugEntries,Map.of(
            DebugScreenEntries.GAME_VERSION,DebugScreenEntryStatus.ALWAYS_ON,
            DebugScreenEntries.GPU_UTILIZATION,DebugScreenEntryStatus.ALWAYS_ON));
        mc.debugEntries.rebuildCurrentList();
        for (int i=0; i<254; ++i) {
            debug.logFrameDuration(1234567L*(i%47+1));
            debug.getTickTimeLogger().logFullSample(new long[]{49000000L+(i%17)*1000000,12500000,3000000,9000000});
            debug.getPingLogger().logSample(i*13%530);
            debug.getBandwidthLogger().logSample(7L*i*i);
        }
        var sub=new ClientDebugSubscriber(Menus.connection,debug);
        if (name.equals("position")) {
            var pos = new net.minecraft.world.phys.Vec3(-18.375,72.125,544.625);
            var feet = net.minecraft.core.BlockPos.containing(pos);
            var entity = net.minecraft.world.entity.Entity.class;
            Fonts.field(entity,"position").set(mc.player,pos);
            Fonts.field(entity,"blockPosition").set(mc.player,feet);
            mc.player.setYRot(225.25f); mc.player.setXRot(-45.25f);
            Fonts.field(net.minecraft.world.level.Level.class,"dimension").set(mc.level,net.minecraft.world.level.Level.OVERWORLD);
            Gui.set(mc.gameRenderer.mainCamera(),"entity",mc.player);
            Gui.set(debug,"lastPos",net.minecraft.world.level.ChunkPos.containing(feet));
            Gui.set(debug,"clientChunk",Fonts.blank(net.minecraft.world.level.chunk.LevelChunk.class));
            mc.debugEntries.setStatus(DebugScreenEntries.PLAYER_POSITION,DebugScreenEntryStatus.ALWAYS_ON);
            mc.debugEntries.setStatus(DebugScreenEntries.PLAYER_SECTION_POSITION,DebugScreenEntryStatus.ALWAYS_ON);
            mc.debugEntries.setStatus(DebugScreenEntries.FPS,DebugScreenEntryStatus.ALWAYS_ON);
        }
        if(name.equals("targets")) {
            var camera=Fonts.blank(CameraPlayer.class);
            var feet=net.minecraft.core.BlockPos.ZERO;
            Fonts.field(net.minecraft.world.entity.Entity.class,"blockPosition").set(camera,feet);
            Gui.set(mc.gameRenderer.mainCamera(),"entity",camera);
            mc.level=Fonts.blank(TargetWorld.class);
            Gui.set(debug,"lastPos",net.minecraft.world.level.ChunkPos.containing(feet));
            Gui.set(debug,"clientChunk",Fonts.blank(net.minecraft.world.level.chunk.LevelChunk.class));
            mc.debugEntries.setStatus(DebugScreenEntries.LOOKING_AT_BLOCK_STATE,DebugScreenEntryStatus.ALWAYS_ON);
            mc.debugEntries.setStatus(DebugScreenEntries.LOOKING_AT_FLUID_STATE,DebugScreenEntryStatus.ALWAYS_ON);
        }
        if(name.equals("keys")) {
            for(int code:new int[]{5,5,10,17,20}) hotkey(mc,code);
            inspect(mc);
        }
        if(name.equals("fps")) { hotkey(mc,31); sub.tick(1); }
        if(name.equals("net")) {
            hotkey(mc,31); sub.tick(1);
            hotkey(mc,32);
            new PingDebugMonitor(Menus.connection,debug.getPingLogger()).tick();
            sub.tick(2);
        }
        if(name.equals("light")) hotkey(mc,33);
        debug.extractRenderState(g);
        Gui.set(mc.gameRenderer.mainCamera(),"entity",null);
        mc.level=((Menus.Player)mc.player).world;
    }
    static final String[] cases = "start in bar dark end slide replace hide challenge challenge2 music recipe text fps net light options search profile mode mode2 position keys targets".split(" ");
    static void frame(BufferedWriter out, Minecraft mc,String name,int w,int h,int scale) throws Exception {
        var window=mc.getWindow();
        var mode=window.getActiveVideoMode();
        String hz=mode==null ? "0" : mode.refreshRateLabel();
        Gui.set(window,"framebufferWidth",w);
        Gui.set(window,"framebufferHeight",h);
        window.setGuiScale(scale);
        var ws=mc.gameRenderer.gameRenderState().windowRenderState;
        ws.guiScale=scale; ws.width=w; ws.height=h;
        Gui.set(mc,"debugEntries",new Entries());
        var overlay = new DebugScreenOverlay(mc);
        Gui.set(mc.gui.hud,"debugOverlay",overlay);
        time(3750);
        var state=new GuiRenderState();
        var g=new GuiGraphicsExtractor(mc,state,0,0);
        Menus.events.clear();
        input="-";
        Gui.input(InputType.MOUSE);
        switch(name) {
            case "start","in","bar","dark","end" -> loading(mc,g,name);
            case "slide","replace","hide","challenge","challenge2","music","recipe" -> toast(mc,g,name);
            case "text","fps","net","light","position","keys","targets" -> debug(mc,g,name,overlay);
            default -> screen(mc,g,name);
        }
        StringBuilder b=new StringBuilder("F\t"+name+"\t"+w+"\t"+h+"\t"+scale+"\t"+input+"\t"+hz+"\n");
        var keys = new TreeMap<String,Integer>();
        for (var e : Menus.events) b.append("A\t").append(e).append('\n');
        Gui.extractElements(b,state);
        Gui.extractDraws(b,keys,state,scale);
        for (var e : keys.entrySet()) out.write("T\t"+e.getKey()+"\t"+e.getValue()+"\n");
        out.append(b).append("Z\n");
        Gui.frames++;
    }
    static void pack(BufferedWriter out,List<Path> paths,int id,boolean probe) throws Exception {
        var stack=new ArrayList<>(Fonts.openPack("vanilla",paths.getFirst()));
        stack.addAll(Fonts.openPack("lang",Path.of("build/fonts/assets")));
        if(id!=0) stack.addAll(Fonts.openPack("extra",paths.get(id)));
        try(var resources=new Gui.GuiResources(stack)) {
            Fonts.loadFonts(resources,false,false);
            var mc=Minecraft.getInstance();
            prepare(mc);
            if(id==0) profiles(out,mc);
            var p=new SpriteLoader(Sheets.GUI_SHEET,16384).loadAndStitch(resources,AtlasIds.GUI,0,Runnable::run,Set.of(GuiMetadataSection.TYPE)).join();
            p.readyForUpload().join();
            try(var light=new UiLightmap();var textures=new TextureManager(resources);var atlases=new AtlasManager(textures,0)) {
                Gui.set(mc.gameRenderer,"uiLightmap",light);
                Gui.set(mc,"atlasManager",atlases);
                Gui.set(mc,"textureManager",textures);
                var atlas=atlases.getAtlasOrThrow(AtlasIds.GUI);
                Gui.set(atlas,"texturesByName",p.regions());
                Gui.set(atlas,"missingSprite",p.regions().get(MissingTextureAtlasSprite.getLocation()));
                Fonts.texture(textures,atlas,Gui.texture("minecraft:gui"));
                out.write("P\t"+id+"\n");
                for(String lang : List.of("en_us","ko_kr")) {
                    Language.inject(ClientLanguage.loadFrom(resources,List.of("en_us",lang).stream().distinct().toList(),false));
                    out.write("L\t"+lang+"\n");
                    for(int[] size : new int[][]{{853,479,1},{1280,720,2},{1367,769,3},{1920,1080,4}}) {
                        Set<String> errors=new HashSet<>();
                        for(String name:cases) try {
                            frame(out,mc,name,size[0],size[1],size[2]);
                        } catch(Throwable e) {
                            System.err.println("Failed "+name);
                            if(errors.add(e.toString())) e.printStackTrace();
                            Menus.screens.current=null;
                        }
                        out.flush();
                        if(!errors.isEmpty()) throw new AssertionError(errors);
                        if(probe) return;
                    }
                }
            } finally {
                for(var sprite:p.regions().values())sprite.contents().close();
                Fonts.fonts.close();
            }
        }
    }
    static long dummy;
    static void run(String[] args) throws Exception {
        // 성능 프로필이 실제 주사율을 묻는다. 창을 띄우지 않는 SDL 가상 디스플레이.
        org.lwjgl.sdl.SDLHints.SDL_SetHint("SDL_VIDEO_DRIVER","dummy");
        if (!org.lwjgl.sdl.SDLInit.SDL_Init(32) || !"dummy".equals(org.lwjgl.sdl.SDLVideo.SDL_GetCurrentVideoDriver()))
            throw new IllegalStateException("SDL dummy");
        dummy=org.lwjgl.sdl.SDLVideo.SDL_CreateWindow("oracle",853,479,8L);
        if (dummy==0) throw new IllegalStateException("SDL dummy window");
        com.mojang.blaze3d.systems.RenderSystem.initRenderThread();
        Fonts.installDevice();
        var paths=Files.readAllLines(Path.of(args[0])).stream().filter(s->!s.isBlank()).map(s->Path.of(s.split("\t")[1])).toList();
        var target=Path.of(args[1]);
        Files.createDirectories(target.toAbsolutePath().getParent());
        boolean probe=args.length>2;
        var clock=(TimeSource.NanoTimeSource)Fonts.field(Util.class,"timeSource").get(null);
        try(var out=Files.newBufferedWriter(target)) {
            pack(out,paths,0,probe);
            if(probe)return;
            int used=0;
            for(int i=1;i<paths.size() && used<2;i++) {
                try(var extra=new Gui.GuiResources(Fonts.openPack("extra",paths.get(i)))) {
                    var changed=extra.listResources("textures/gui/sprites",k->k.getNamespace().equals("minecraft")&&k.getPath().endsWith(".png"));
                    if(changed.keySet().stream().noneMatch(k->Files.exists(paths.getFirst().resolve("assets/minecraft/"+k.getPath()))))continue;
                }
                pack(out,paths,i,false);
                used++;
            }
            if(used==0)throw new AssertionError("missing GUI packs");
            out.write("END\t"+Gui.frames+"\n");
        } finally {
            Util.setTimeSource(clock);
            org.lwjgl.sdl.SDLVideo.SDL_DestroyWindow(dummy);
            org.lwjgl.sdl.SDLInit.SDL_Quit();
        }
        System.out.printf("%d frames, %d elements, %d draws%n",Gui.frames,Gui.elements,Gui.draws);
    }
}
