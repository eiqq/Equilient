import com.mojang.blaze3d.platform.TextInputManager;
import com.mojang.blaze3d.platform.Window;
import com.mojang.brigadier.CommandDispatcher;
import com.mojang.brigadier.StringReader;
import io.netty.buffer.Unpooled;
import java.io.BufferedWriter;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.*;
import net.minecraft.SharedConstants;
import net.minecraft.client.*;
import net.minecraft.client.gui.GuiGraphicsExtractor;
import net.minecraft.client.gui.components.*;
import net.minecraft.client.gui.components.tabs.*;
import net.minecraft.client.input.*;
import net.minecraft.client.multiplayer.*;
import net.minecraft.client.renderer.*;
import net.minecraft.client.renderer.state.GameRenderState;
import net.minecraft.client.renderer.state.gui.GuiRenderState;
import net.minecraft.client.renderer.texture.*;
import net.minecraft.client.resources.language.ClientLanguage;
import net.minecraft.client.resources.sounds.AbstractSoundInstance;
import net.minecraft.client.resources.sounds.SoundInstance;
import net.minecraft.client.sounds.SoundEngine;
import net.minecraft.util.Util;
import net.minecraft.client.resources.metadata.gui.GuiMetadataSection;
import net.minecraft.client.resources.model.sprite.AtlasManager;
import net.minecraft.commands.Commands;
import net.minecraft.commands.SuggestionBox;
import net.minecraft.commands.suggestions.SuggestionContext;
import net.minecraft.commands.arguments.*;
import net.minecraft.data.AtlasIds;
import net.minecraft.data.registries.VanillaRegistries;
import net.minecraft.locale.Language;
import net.minecraft.network.FriendlyByteBuf;
import net.minecraft.network.chat.*;
import net.minecraft.network.protocol.Packet;
import net.minecraft.network.protocol.common.ServerboundCustomClickActionPacket;
import net.minecraft.network.protocol.game.ClientboundCustomChatCompletionsPacket.Action;
import net.minecraft.network.protocol.game.*;
import net.minecraft.server.Bootstrap;

// dev/tools/oracle.sh Chat dev/packs.txt build/chat/oracle.tsv
// 네트워크와 창만 가짜다. 패킷은 실제 클라이언트의 send에서 코덱으로 내보낸다.
public class Chat {
    static void generate(String path) throws Exception {
        var out = new StringBuilder("// dev/tools/oracle.sh Chat --generate src/commands_data.cpp\n#include <string_view>\n\nnamespace mc::command_data {\nstd::string_view words(std::string_view key) {\n");
        java.util.function.BiConsumer<String,java.util.stream.Stream<String>> emit = (name, values) -> out.append("    if (key == \"").append(name).append("\") return \"").append(values.sorted().collect(java.util.stream.Collectors.joining(" "))).append("\";\n");
        for (var arg : new com.mojang.brigadier.arguments.ArgumentType<?>[]{TeamColorArgument.teamColor(), HexColorArgument.hexColor(), OperationArgument.operation(), ScoreboardSlotArgument.displaySlot(), SlotArgument.slot(), SlotsArgument.slots(), EntityAnchorArgument.anchor(), TemplateMirrorArgument.templateMirror(), TemplateRotationArgument.templateRotation(), HeightmapTypeArgument.heightmap()}) {
            var raw = SerializableArgument.unwrapOrThrow(arg);
            String name = net.minecraft.core.registries.BuiltInRegistries.COMMAND_ARGUMENT_TYPE.getKey(raw.type()).getPath();
            emit.accept(name, raw.listSuggestions(null, new com.mojang.brigadier.suggestion.SuggestionsBuilder("",0)).join().getList().stream().map(s -> s.getText()));
        }
        emit.accept("gamemode", java.util.Arrays.stream(net.minecraft.world.level.GameType.values()).map(t -> t.getName()));
        emit.accept("swing_animation", java.util.Arrays.stream(net.minecraft.world.item.SwingAnimationType.values()).map(t -> t.getSerializedName()));
        emit.accept("objective_criteria", net.minecraft.world.scores.criteria.ObjectiveCriteria.getCustomCriteriaNames().stream());
        emit.accept("summonable_entities", net.minecraft.core.registries.BuiltInRegistries.ENTITY_TYPE.stream().filter(t -> t.canSummon()).map(t -> net.minecraft.core.registries.BuiltInRegistries.ENTITY_TYPE.getKey(t).toString()));
        for (String input : new String[]{"@", "@e[", "@e[sort=", "@p[", "@s["}) {
            var parser = new net.minecraft.commands.arguments.selector.EntitySelectorParser(new com.mojang.brigadier.StringReader(input), true);
            try { parser.parse(); } catch (com.mojang.brigadier.exceptions.CommandSyntaxException ignored) {}
            var list = parser.fillSuggestions(new com.mojang.brigadier.suggestion.SuggestionsBuilder(input,0), b -> {}).join().getList();
            emit.accept(input, list.stream().map(s -> s.getText()));
            emit.accept(input+"#", list.stream().filter(s -> s.getTooltip() instanceof net.minecraft.network.chat.Component).map(s -> s.getText()+":"+((net.minecraft.network.chat.contents.TranslatableContents)((net.minecraft.network.chat.Component)s.getTooltip()).getContents()).getKey()));
        }
        java.nio.file.Files.writeString(java.nio.file.Path.of(path),out.append("    return {};\n}\n}  // namespace mc::command_data\n"));
    }

    static BufferedWriter out;
    static void row(Object... fields) throws Exception {
        for (int i = 0; i < fields.length; ++i) {
            if (i > 0) out.write('\t');
            out.write(String.valueOf(fields[i]));
        }
        out.write('\n');
    }
    static class Listener extends ClientPacketListener {
        Listener() { super(null, null, null); }
        Packet<?> captured;
        @Override public void send(Packet<?> p) {
            if (captured != null) throw new IllegalStateException("extra packet " + captured);
            captured = p;
        }
        void install(String name, Object value) throws Exception {
            for (Class<?> c = ClientPacketListener.class; ; c = c.getSuperclass()) try {  // commandSuggestions 는 부모에 있다
                Fonts.field(c, name).set(this, value);
                return;
            } catch (NoSuchFieldException e) { if (c == Object.class) throw e; }
        }
        String encode() {
            var buf = new FriendlyByteBuf(Unpooled.buffer());
            try {
                switch (captured) {
                    case ServerboundChatAckPacket p -> ServerboundChatAckPacket.STREAM_CODEC.encode(buf, p);
                    case ServerboundChatPacket p -> ServerboundChatPacket.STREAM_CODEC.encode(buf, p);
                    case ServerboundChatCommandPacket p -> ServerboundChatCommandPacket.STREAM_CODEC.encode(buf, p);
                    case ServerboundChatCommandSignedPacket p -> ServerboundChatCommandSignedPacket.STREAM_CODEC.encode(buf, p);
                    case ServerboundCommandSuggestionPacket p -> ServerboundCommandSuggestionPacket.STREAM_CODEC.encode(buf, p);
                    case ServerboundCustomClickActionPacket p -> ServerboundCustomClickActionPacket.STREAM_CODEC.encode(buf, p);
                    default -> throw new IllegalStateException("unexpected packet " + captured);
                }
                captured = null;
                return io.netty.buffer.ByteBufUtil.hexDump(buf);
            } finally { buf.release(); }
        }
        void submit(String input) throws Exception {
            if (input.startsWith("/")) sendCommand(input.substring(1));
            else sendChat(input);
            switch (captured) {
                case ServerboundChatPacket p -> row("B", input, p.timeStamp().toEpochMilli(), p.salt(), "CHAT", encode());
                case ServerboundChatCommandPacket p -> row("B", input, 0, 0, "CHAT_COMMAND", encode());
                case ServerboundChatCommandSignedPacket p -> row("B", input, p.timeStamp().toEpochMilli(), p.salt(), "CHAT_COMMAND_SIGNED", encode());
                default -> throw new IllegalStateException("unexpected packet " + captured);
            }
        }
        MessageSignature signature(int i) {
            byte[] signature = new byte[256];
            Arrays.fill(signature, (byte)i);
            // 일정한 256바이트만 쓰면 서로 다른 서명의 체크섬 하위 바이트가 같다.
            signature[255] = (byte)(i * 7 + 19);
            return new MessageSignature(signature);
        }
        void receive(int i) throws Exception {
            boolean shown = i % 4 != 2;
            markMessageAsProcessed(signature(i), shown);
            row("A", i, shown ? 1 : 0, captured == null ? "-" : encode());
        }
    }
    @SuppressWarnings("unchecked")
    static Listener commands() throws Exception {
        // SuggestionBox.toPacket 은 플레이어가 쓸 수 있는 것만 보낸다. 여기서는 모든 권한을 가진 사람처럼 나무를 통째로 보낸다
        var context = Commands.createValidationContext();
        var server = Commands.createVanilla(Commands.CommandSelection.DEDICATED, context).suggestionBox();
        var inspector = (ClientboundCommandsPacket.NodeInspector<SuggestionContext>)Fonts.field(SuggestionBox.class, "COMMAND_NODE_INSPECTOR").get(null);
        var tree = new ClientboundCommandsPacket(((CommandDispatcher<SuggestionContext>)Fonts.field(SuggestionBox.class.getSuperclass(), "dispatcher").get(server)).getRoot(), inspector);
        var builtin = net.minecraft.core.RegistryAccess.fromRegistryOfRegistries(net.minecraft.core.registries.BuiltInRegistries.REGISTRY);
        var buf = new net.minecraft.network.RegistryFriendlyByteBuf(Unpooled.buffer(), builtin);
        try {
            ClientboundCommandsPacket.STREAM_CODEC.encode(buf, tree);
            row("C", io.netty.buffer.ByteBufUtil.hexDump(buf));
            tree = ClientboundCommandsPacket.STREAM_CODEC.decode(buf);
        } finally { buf.release(); }
        var client = Fonts.blank(Listener.class);
        client.install("registryAccess", builtin);
        client.install("enabledFeatures", context.enabledFeatures());
        var local = SuggestionBox.fromPacket(tree);
        var source = new ClientSuggestionContext(client, Minecraft.getInstance(), net.minecraft.server.permissions.PermissionSet.ALL_PERMISSIONS);
        client.install("commandSuggestions", local);
        client.install("suggestionsProvider", source);
        client.install("playerInfoMap", Map.of());
        client.install("listedPlayers", Set.of());
        client.install("scoreboard", new net.minecraft.world.scores.Scoreboard());
        client.install("signedMessageEncoder", SignedMessageChain.Encoder.UNSIGNED);
        var tracker = new LastSeenMessagesTracker(20);
        client.install("lastSeenMessages", tracker);
        for (String input : List.of("/", "/gamem", "/gamemode ", "/gamemode cr", "/tp @", "/tp @a ", "/say 안녕", "/give @s stone", "/help", "/weather ",
                "/msg @a test", "/scoreboard objectives ", "/team modify foo color ", "/execute as @s run say hi", "/kill @e[", "/kill @e[sort=", "/setblock ~ ", "/time set ",
                "/setblock ~ ~ ~ oak_stairs[", "/give @s stone[custom_name=", "/tp ~ ~ ~", "/team modify foo color bl",
                "/kill @e[type=minecraft:pig", "/execute as @a run gamemode cre")) {
            var reader = new StringReader(input);
            reader.skip();
            var parsed = local.parse(reader, source);
            var pending = parsed.computeSuggestions();
            if (!pending.isDone()) {
                var request = (ServerboundCommandSuggestionPacket)client.captured;
                var response = new ClientboundCommandSuggestionsPacket(request.id(),
                    new com.mojang.brigadier.suggestion.SuggestionsBuilder(input,input.length())
                        .suggest("100").suggest("300",Component.literal("Ticks")).build());
                var reply = new net.minecraft.network.RegistryFriendlyByteBuf(Unpooled.buffer(),client.registryAccess());
                try {
                    ClientboundCommandSuggestionsPacket.STREAM_CODEC.encode(reply,response);
                    row("Q",input,client.encode(),io.netty.buffer.ByteBufUtil.hexDump(reply));
                    source.completeCustomSuggestions(response.id(),response.toSuggestions());
                } finally { reply.release(); }
            }
            var s = pending.join();
            var line = new ArrayList<Object>(List.of("S", input, parsed.parseResults().getReader().getCursor(), s.getRange().getStart(), s.getRange().getEnd()));
            for (var suggestion : s.getList()) line.add(suggestion.getText());
            row(line.toArray());
        }
        var mc = Minecraft.getInstance();
        mc.player = Fonts.blank(Hud.Player.class);
        Fonts.field(net.minecraft.client.player.LocalPlayer.class,"connection").set(mc.player,client);
        Script.click(mc);
        row("H",client.encode());
        for (var packet : List.of(new ClientboundCustomChatCompletionsPacket(Action.SET,List.of("Peter","Alex")),
                new ClientboundCustomChatCompletionsPacket(Action.ADD,List.of("Alex","hello","채팅")),
                new ClientboundCustomChatCompletionsPacket(Action.REMOVE,List.of("Peter","unknown")),
                new ClientboundCustomChatCompletionsPacket(Action.SET,List.of()))) {
            var data = Unpooled.buffer();
            try {
                ClientboundCustomChatCompletionsPacket.STREAM_CODEC.encode(data,packet);
                source.modifyCustomCompletions(packet.action(),packet.entries());
                var line = new ArrayList<Object>(List.of("J",io.netty.buffer.ByteBufUtil.hexDump(data)));
                var words = SuggestionContext.suggest(source.customTabSuggestions(),
                    new com.mojang.brigadier.suggestion.SuggestionsBuilder("hi ",3)).join();
                for (var suggestion : words.getList()) line.add(suggestion.getText());
                row(line.toArray());
            } finally { data.release(); }
        }
        client.submit("Hello 한글");
        for (int i = 1; i <= 70; ++i) {
            client.receive(i);
            if (i % 7 == 0) client.receive(i);
        }
        client.submit("/list");
        tracker.ignorePending(client.signature(68));
        row("I", 68);
        client.submit("/say Hello");
        tracker.ignorePending(client.signature(69));
        row("I", 69);
        client.submit("/msg @s hello");
        client.receive(199);
        client.submit("/execute as @s run say hi");
        client.submit("😀");
        out.flush();
        return client;
    }

    static class Keys extends KeyboardHandler {
        String text = "";
        Keys(Minecraft mc) { super(mc); }
        @Override public String getClipboard() { return text; }
        @Override public void setClipboard(String value) { text = value; }
    }
    static class Script extends net.minecraft.client.gui.screens.Screen {
        Script() { super(Component.empty()); width = 320; height = 240; }
        static void click(Minecraft mc) {
            defaultHandleGameClickEvent(new ClickEvent.Custom(Gui.id("test"), Optional.of(net.minecraft.nbt.StringTag.valueOf("한😀"))),mc,null);
        }
        void navigation() throws Exception {
            for (int i = 0; i < 6; ++i)
                addRenderableWidget(Button.builder(Component.empty(), b -> {}).bounds(10+i%3*90,10+i/3*30,80,20).build()).active = i != 1;
            for (int code : new int[]{9,9,1073741905,1073741904,1073741906,1073741903,9,9,9,9,-9,-9,1073741905,1073741903}) {
                keyPressed(event(Math.abs(code), code < 0 ? 1 : 0));
                row("N", Math.abs(code), code < 0 ? 1 : 0, children().indexOf(getFocused()));
            }
        }
    }
    static KeyEvent event(int code, int mods) {
        int key = switch(code) {
            case 8 -> 42;
            case 9 -> 43;
            case 127 -> 76;
            default -> code > 1073741824 ? code & 1023 : code - 93;
        };
        return new KeyEvent(key, code, mods, false);
    }
    static class Typing {
        final EditBox box;
        final Keys keys;
        Typing(Minecraft mc) {
            box = new EditBox(mc.font, 10, 10, 66, 20, Component.empty());
            box.setFocused(true);
            keys = (Keys)mc.keyboardHandler;
        }
        void action(String op, Object arg, int mods) throws Exception {
            int code = arg instanceof Integer n ? n : 0;
            var mouse = new MouseButtonEvent(code, 15, new MouseButtonInfo(1, mods));
            boolean consumed = switch (op) {
                case "P" -> { keys.text = arg.toString(); yield true; }
                case "M", "X" -> box.mouseClicked(mouse, op.equals("X"));
                case "D" -> box.mouseDragged(mouse, 5, 0);
                case "T" -> box.charTyped(new CharacterEvent(code));
                case "K" -> box.keyPressed(event(code, mods));
                default -> throw new IllegalArgumentException(op);
            };
            row("R", op, arg, mods, consumed ? 1 : 0, box.getValue(), box.getCursorPosition(), Gui.get(box,"highlightPos"), Gui.get(box,"displayPos"), keys.text);
        }
        void run() throws Exception {
            for (int cp : "One two 한글 😀".codePoints().toArray()) action("T", cp, 0);
            action("K", 1073741904, 1);
            action("K", 99, 64);
            action("K", 1073741904, 65);
            action("K", 120, 64);
            action("K", 1073741898, 0);
            action("K", 118, 64);
            action("K", 1073741903, 64);
            action("K", 127, 64);
            action("K", 1073741901, 0);
            action("K", 8, 64);
            action("P", "long paste §abc 1234567890 ABCDEFGHIJ", 0);
            action("K", 118, 64);
            action("K", 122, 64);
            action("M", 17, 0);
            action("D", 49, 0);
            action("X", 22, 0);
            action("M", 58, 1);
            action("K", 97, 64);
            action("K", 8, 0);
            action("T", 167, 0);
            action("T", 13, 0);
            box.setFocused(false);
        }
    }
    static void widget(GuiGraphicsExtractor g, AbstractWidget widget, int state) {
        if (state == 2) widget.setFocused(true);
        if (state == 3) widget.active = false;
        // 26.4 는 마지막으로 쓴 것이 키보드일 때만 초점을 강조한다 (AbstractWidget.isHighlighted)
        Gui.input(state == 2 ? InputType.KEYBOARD_TAB : InputType.MOUSE);
        widget.extractRenderState(Gui.at(g, state == 1 ? widget.getX()+1 : -1, state == 1 ? widget.getY()+1 : -1));
        Gui.input(InputType.MOUSE);
    }
    static void draw(Minecraft mc, GuiGraphicsExtractor g, int state) {
        var font = mc.font;
        var sprite = Gui.id("hud/crosshair");
        widget(g, Button.builder(Component.translatable("gui.done"), b -> {}).bounds(10,10,100,20).build(), state);
        widget(g, new ImageButton(120,10,20,20,new WidgetSprites(sprite), b -> {}), state);
        var icon = SpriteIconButton.builder(Component.literal("Go"), b -> {}, false).size(100,20).sprite(sprite,16,16).build();
        icon.setPosition(150,10);
        widget(g, icon, state);
        widget(g, new PlainTextButton(260,10,60,20,Component.literal("Link"), b -> {}, font), state);
        widget(g, Checkbox.builder(Component.literal("Check"),font).pos(10,40).maxWidth(100).selected((state&1)!=0).build(), state);
        widget(g, CycleButton.<String>builder(Component::literal, (state&1)==0 ? "A" : "B").withValues("A","B").create(120,40,100,20,Component.literal("Mode")),state);
        widget(g, new AbstractSliderButton(230,40,100,20,Component.literal("Speed"),.625) {
            @Override protected void updateMessage() {}
            @Override protected void applyValue() {}
        }, state);
        var edit = new EditBox(font,10,70,100,20,Component.empty());
        edit.setHint(Component.literal("Hint"));
        if (state > 0) edit.setValue("Hello 한글");
        if (state == 1) edit.setSuggestion(" world");
        if (state == 2) {
            edit.moveCursorTo(2, true);
            edit.preeditUpdated(PreeditEvent.fromSdlTextEditing("가나다",1,1));
        }
        if (state == 3) edit.setEditable(false);
        widget(g, edit, state);
        widget(g, new StringWidget(120,70,100,20,Component.literal("Label"),font),state);
        widget(g, new MultiLineTextWidget(230,70,Component.literal("one two three four five six"),font).setMaxWidth(100),state);
        var multi = MultiLineEditBox.builder().setX(10).setY(100).setPlaceholder(Component.literal("Type")).build(font,150,50,Component.empty());
        multi.setCharacterLimit(80);
        if (state > 0) multi.setValue("line one\n한글 line two");
        widget(g, multi, state);
        Gui.at(g,0,0).extractDeferredElements();
    }



    // 실제 사운드 엔진이 샘플을 고르기 전의 이벤트와 배율을 기록한다.
    static class Speaker extends net.minecraft.client.sounds.SoundManager {
        SoundInstance sound;
        Speaker() { super(null); }
        @Override public SoundEngine.PlayResult play(SoundInstance next) {
            if (sound != null) throw new IllegalStateException("duplicate sound");
            sound = next;
            return SoundEngine.PlayResult.STARTED;
        }
    }
    static void clicks(Minecraft mc) throws Exception {
        var speaker = Fonts.blank(Speaker.class);
        Gui.set(mc,"soundManager",speaker);
        int[] pressed = {0};
        var button = Button.builder(Component.empty(),b -> ++pressed[0]).bounds(10,10,80,20).build();
        for (String op : List.of("click","right","space","enter","disabled")) {
            int mods = op.equals("click") ? 1 : 0;
            button.active = !op.equals("disabled");
            boolean handled = switch(op) {
                case "space" -> button.keyPressed(new KeyEvent(44,32,mods,false));
                case "enter" -> button.keyPressed(new KeyEvent(40,13,mods,false));
                default -> button.mouseClicked(new MouseButtonEvent(15,15,new MouseButtonInfo(op.equals("right") ? 3 : 1,mods)),false);
            };
            var sound = speaker.sound;
            row("K",op,mods,handled ? 1 : 0,pressed[0],sound == null ? "-" : sound.getIdentifier(),
                sound == null ? 0 : Fonts.field(AbstractSoundInstance.class,"volume").getFloat(sound),
                sound == null ? 0 : Fonts.field(AbstractSoundInstance.class,"pitch").getFloat(sound));
            speaker.sound = null;
        }
    }
    static long millis;
    static void tooltip(Minecraft mc, GuiGraphicsExtractor g, int n) {
        int x = n==3 ? g.guiWidth()-84 : 10, y = n==3 ? g.guiHeight()-24 : 10;
        var button = Button.builder(Component.literal("Tip"),b -> {}).bounds(x,y,80,20).build();
        button.setTooltip(Tooltip.create(Component.literal("Hover 한글")));
        button.setTooltipDelay(java.time.Duration.ofMillis(100));
        if (n == 2) {
            Gui.input(InputType.KEYBOARD_TAB);
            button.setFocused(true);
        }
        int mx = n==2 ? -1 : x+75, my = n==2 ? -1 : y+8;
        Gui.at(g,mx,my);
        button.extractRenderState(g);
        millis = n==0 ? 100 : 101;
        button.extractRenderState(g);
        g.extractDeferredElements();
        Gui.input(InputType.MOUSE);
    }
    static Listener connection;
    static final List<String> inputs = List.of("/gamem", "/gamemode ", "/tp @", "/say Hello");
    static class Prompt extends Script {
        EditBox input;
        CommandSuggestions suggestions;
        Prompt(int w, int h, String text) {
            width = w;
            height = h;
            input = new EditBox(Fonts.strictFont,4,h-12,w-4,12,Component.empty());
            input.setMaxLength(256);
            input.setBordered(false);
            input.setCanLoseFocus(false);
            addRenderableWidget(input);
            setInitialFocus(input);
            suggestions = new CommandSuggestions(minecraft,this,input,font,false,false,1,10,true,0xd0000000);
            suggestions.setAllowHiding(false);
            suggestions.setAllowSuggestions(true);
            input.setResponder(v -> suggestions.updateCommandInfo());
            input.setValue(text);
        }
        void draw(GuiGraphicsExtractor g) {
            input.setFocused(true);
            input.extractRenderState(Gui.at(g,-1,-1));
            suggestions.extractRenderState(g);
        }
    }
    static void tabs() throws Exception {
        for (var input : List.of("/gamem","/gamemode ","/tp @")) {
            var prompt = new Prompt(320,240,input);
            for (int code : new int[]{9,9,-9,1073741905,9,1073741906,9}) {
                if (!prompt.suggestions.keyPressed(event(Math.abs(code),code<0 ? 1 : 0))) throw new IllegalStateException("completion " + input);
                row("U",input,Math.abs(code),code<0 ? 1 : 0,prompt.input.getValue(),prompt.input.getCursorPosition());
            }
        }
    }
    static class Line extends ObjectSelectionList.Entry<Line> {
        int index;
        Line(int n) { index = n; }
        @Override public Component getNarration() { return Component.empty(); }
        @Override public void extractContent(GuiGraphicsExtractor g, boolean hovered) {
            g.text(Fonts.font,String.valueOf(index),getX()+2,getY()+2,-1);
        }
    }
    static class Rows extends ObjectSelectionList<Line> {
        Rows(int width) {
            super(Minecraft.getInstance(),width,100,40,20);
            for (int i=0; i<10; ++i) addEntry(new Line(i));
        }
        @Override public int getRowWidth() { return 220; }
    }
    static void lists(GuiGraphicsExtractor g, int n) {
        var manager = new TabManager(t -> {},t -> {});
        var tabs = MenuTabBar.builder(manager,g.guiWidth());
        for (String name : List.of("A","B","C")) tabs.addTab(Component.literal(name),new GridLayoutTab());
        var bar = tabs.build();
        bar.arrangeElements(g.guiWidth());
        bar.selectTab(n%3,false);
        if (n == 2) bar.setFocused(bar.children().get(n%3));
        if (n == 3) for (int i=0; i<3; ++i) bar.setTabActiveState(i,false);
        Gui.input(n == 2 ? InputType.KEYBOARD_TAB : InputType.MOUSE);
        bar.extractRenderState(Gui.at(g,n==1 ? g.guiWidth()/2 : -1,n==1 ? 10 : -1));
        var list = new Rows(g.guiWidth());
        list.setSelected(list.children().get(2));
        if (n == 2) list.setFocused(list.getSelected());
        list.setScrollAmount(n*9);
        list.extractRenderState(Gui.at(g,-1,-1));
        Gui.input(InputType.MOUSE);
        var label = FocusableTextWidget.builder(Component.literal("Focus"),Fonts.font).maxWidth(120).build();
        label.setPosition(10,155);
        widget(g,label,n);
        var scroll = new AbstractTextAreaWidget(150,155,140,60,Component.empty(),AbstractScrollArea.defaultSettings(9)) {
            @Override protected int getInnerHeight() { return 108; }
            @Override protected void extractContents(GuiGraphicsExtractor out) {
                for (int i=0; i<12; ++i) out.text(Fonts.font,String.valueOf(i),154,159+i*9,-1);
            }
            @Override protected void updateWidgetNarration(net.minecraft.client.gui.narration.NarrationElementOutput output) {}
        };
        scroll.setScrollAmount(n*9);
        widget(g,scroll,n);
    }
    static void frame(Minecraft mc, int width, int height, int scale, String name, int n) throws Exception {
        var window = mc.getWindow();
        Gui.set(window,"framebufferWidth",width);
        Gui.set(window,"framebufferHeight",height);
        window.setGuiScale(scale);
        var ws = mc.gameRenderer.gameRenderState().windowRenderState;
        ws.guiScale = scale;
        ws.width = width;
        ws.height = height;
        var state = new GuiRenderState();
        var g = new GuiGraphicsExtractor(mc,state,0,0);
        millis = 0;
        switch (name) {
            case "widgets" -> draw(mc,g,n);
            case "tooltip" -> tooltip(mc,g,n);
            case "chat" -> new Prompt(g.guiWidth(),g.guiHeight(),inputs.get(n)).draw(g);
            case "lists" -> lists(g,n);
            default -> throw new IllegalStateException(name);
        }
        var data = new StringBuilder();
        var keys = new TreeMap<String,Integer>();
        Gui.extractElements(data,state);
        Gui.extractDraws(data,keys,state,scale);
        for (var e : keys.entrySet()) row("T",e.getKey(),e.getValue());
        row("F",name+n,width,height,scale);
        out.append(data).append("Z\n");
        ++Gui.frames;
    }
    static boolean pack(int num, Path vanilla, Path pack) throws Exception {
        var stack = new ArrayList<>(Fonts.openPack("vanilla",vanilla));
        // Fonts 정답지에 풀어 둔 한글 번역과 글꼴도 원래 자리에 얹는다.
        stack.addAll(Fonts.openPack("index",Path.of("build/fonts/assets")));
        if (num != 0) stack.addAll(Fonts.openPack("extra",pack));
        try (var resources = new Gui.GuiResources(stack)) {
            if (num != 0) {
                var replacements = resources.listResources("textures/gui/sprites", id -> id.getPath().endsWith(".png")).values().stream()
                    .filter(r -> r.sourcePackId().equals("extra")).count();
                if (replacements == 0) return false;
                System.out.println("pack "+num+": "+replacements+" GUI sprites");
            }
            Fonts.loadFonts(resources,false,false);
            var mc = Minecraft.getInstance();
            Gui.option(mc,"textureFiltering",TextureFilteringMethod.NONE);
            Gui.set(mc,"font",Fonts.font);
            Gui.set(mc,"window",Fonts.blank(Window.class));
            Gui.set(mc,"gui",Fonts.blank(net.minecraft.client.gui.Gui.class));
            Gui.set(mc,"keyboardHandler",new Keys(mc));
            Gui.set(mc,"textInputManager",new TextInputManager(mc.getWindow()) {
                @Override public void onTextInputFocusChange(Object owner,boolean focus) {}
                @Override public void setTextInputArea(int l,int t,int r,int b) {}
            });
            Gui.set(mc,"mouseHandler",Fonts.blank(Gui.Mouse.class));
            Gui.input(InputType.MOUSE);
            Gui.set(mc,"deltaTracker",Fonts.blank(DeltaTracker.Timer.class));
            var renderer = Fonts.blank(GameRenderer.class);
            Gui.set(mc,"gameRenderer",renderer);
            Gui.set(renderer,"mainCamera",Fonts.blank(Camera.class));
            Gui.set(renderer,"gameRenderState",new GameRenderState());
            Gui.set(renderer,"useUiLightmap",true);
            var p = new SpriteLoader(Sheets.GUI_SHEET,16384).loadAndStitch(resources,AtlasIds.GUI,0,Runnable::run,Set.of(GuiMetadataSection.TYPE)).join();
            p.readyForUpload().join();
            try (var light = new UiLightmap(); var textures = new TextureManager(resources); var atlases = new AtlasManager(textures,0)) {
                Gui.set(renderer,"uiLightmap",light);
                Gui.set(mc,"atlasManager",atlases);
                Gui.set(mc,"textureManager",textures);
                var gui = atlases.getAtlasOrThrow(AtlasIds.GUI);
                Gui.set(gui,"texturesByName",p.regions());
                Gui.set(gui,"missingSprite",p.regions().get(MissingTextureAtlasSprite.getLocation()));
                Fonts.texture(textures,gui,Gui.texture("minecraft:gui"));
                if (num == 0) connection = commands();
                mc.player = Fonts.blank(Hud.Player.class);
                Fonts.field(net.minecraft.client.player.LocalPlayer.class,"connection").set(mc.player,connection);
                Gui.option(mc,"autoSuggestions",true);
                Gui.option(mc,"narrator",NarratorStatus.OFF);
                var narrator = Fonts.blank(GameNarrator.class);
                Gui.set(narrator,"minecraft",mc);
                Gui.set(mc,"narrator",narrator);
                row("P",num);
                for (var language : List.of("en_us","ko_kr")) {
                    Language.inject(ClientLanguage.loadFrom(resources, language.equals("en_us") ? List.of(language) : List.of("en_us",language), false));
                    row("L",language);
                    if (num == 0 && language.equals("en_us")) {
                        new Typing(mc).run();
                        new Script().navigation();
                        tabs();
                        clicks(mc);
                    }
                    // 조합 중 깜박임과 툴팁 지연 시간을 PC 부하와 분리한다.
                    Util.setTimeSource(() -> millis*1_000_000L);
                    try {
                        for (int[] size : new int[][]{{853,479,1},{1280,720,2},{1367,769,3},{1920,1080,4}})
                            for (var name : List.of("widgets","lists","chat","tooltip"))
                                for (int n = 0; n < 4; n++) frame(mc,size[0],size[1],size[2],name,n);
                    } finally { Util.setTimeSource(System::nanoTime); }
                    out.flush();
                }
            } finally {
                for (var sprite : p.regions().values()) sprite.contents().close();
                Fonts.fonts.close();
            }
        }
        return true;
    }
    public static void main(String[] args) throws Exception {
        SharedConstants.tryDetectVersion();
        Bootstrap.bootStrap();
        if (args.length == 2 && args[0].equals("--generate")) {
            generate(args[1]);
            return;
        }
        com.mojang.blaze3d.systems.RenderSystem.initRenderThread();
        Fonts.installDevice();
        net.minecraft.client.core.registries.BuiltInClientRegistries.bootStrap();
        var paths = Files.readAllLines(Path.of(args.length > 0 ? args[0] : "dev/packs.txt")).stream()
            .filter(s -> !s.isBlank()).map(s -> Path.of(s.split("\t")[1])).toList();
        var target = Path.of(args.length > 1 ? args[1] : "build/chat/oracle.tsv");
        Files.createDirectories(target.toAbsolutePath().getParent());
        // 검사가 도는 동안에도 이전에 완성된 정답지를 읽을 수 있게 한다.
        var temporary = target.resolveSibling(target.getFileName()+".partial");
        try (var writer = Files.newBufferedWriter(temporary)) {
            out = writer;
            int count = 0;
            for (int i=0; i<paths.size() && count<3; ++i)
                if (pack(i,paths.getFirst(),paths.get(i))) ++count;
            if (count != 3) throw new IllegalStateException("need two GUI packs");
        }
        Files.move(temporary,target,java.nio.file.StandardCopyOption.REPLACE_EXISTING);
        System.out.printf("%d frames, %d elements, %d draws%n", Gui.frames, Gui.elements, Gui.draws);
    }
}
