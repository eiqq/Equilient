import java.io.*;
import java.nio.file.*;
import java.util.*;
import java.util.stream.Collectors;
import com.mojang.serialization.DynamicOps;
import net.minecraft.core.registries.BuiltInRegistries;
import net.minecraft.core.registries.Registries;
import net.minecraft.core.component.DataComponents;
import net.minecraft.nbt.*;
import net.minecraft.network.chat.Component;
import net.minecraft.network.chat.ComponentSerialization;
import net.minecraft.network.chat.contents.TranslatableContents;
import net.minecraft.world.flag.FeatureFlags;
import net.minecraft.world.item.*;
import net.minecraft.world.item.Items;
import net.minecraft.world.entity.npc.villager.VillagerData;
import net.minecraft.world.level.block.entity.BeaconBlockEntity;
import net.minecraft.client.gui.screens.inventory.*;
import net.minecraft.client.gui.screens.recipebook.*;
import net.minecraft.client.renderer.entity.*;
import net.minecraft.client.renderer.entity.state.LivingEntityRenderState;
import net.minecraft.world.entity.Entity;

// dev/tools/oracle.sh Containers build/containers
public class Containers {
    static DynamicOps<Tag> ops;
    static Item.TooltipContext context;
    static String stack(ItemStack s) { return ItemStack.CODEC.encodeStart(ops,s).getOrThrow().toString(); }
    static String component(Component c) { return ComponentSerialization.CODEC.encodeStart(ops,c).getOrThrow().toString(); }
    static String csv(List<?> l) { return l.stream().map(Object::toString).collect(Collectors.joining(",")); }
    @SuppressWarnings("deprecation")
    static void tooltipTables() throws Exception {
        var lookup=Interaction.lookup;
        var out=Files.newBufferedWriter(Path.of("data/container_tooltips.tsv"));
        try(out) {
            for(var e:BuiltInRegistries.ENTITY_TYPE) out.write("Y\t"+BuiltInRegistries.ENTITY_TYPE.getKey(e)+"\t"+(e.isAllowedInPeaceful()?1:0)+"\t"+(e.onlyOpCanSetNbt()?1:0)+"\n");
            for(var e:BuiltInRegistries.BLOCK_ENTITY_TYPE) if(e.onlyOpCanSetNbt()) out.write("B\t"+BuiltInRegistries.BLOCK_ENTITY_TYPE.getKey(e)+"\n");
            for(var i:BuiltInRegistries.ITEM) if(i instanceof SpawnEggItem) out.write("G\t"+BuiltInRegistries.ITEM.getKey(i)+"\n");
            for(var a:BuiltInRegistries.ATTRIBUTE) out.write("A\t"+BuiltInRegistries.ATTRIBUTE.getKey(a)+"\t"+a.getDescriptionId()+"\t"+a.getStyle(true).ordinal()+"\t"+a.getStyle(false).ordinal()+"\n");
            for(var e:BuiltInRegistries.MOB_EFFECT) {
                var b=new StringBuilder("E\t"+BuiltInRegistries.MOB_EFFECT.getKey(e)+"\t"+e.getDescriptionId()+"\t"+e.getCategory().getTooltipFormatting().ordinal());
                e.createModifiers(0,(attr,m)->b.append("\t"+attr.getRegisteredName()+","+m.operation().id()+","+m.amount()));
                out.write(b+"\n");
            }
            for(var p:BuiltInRegistries.POTION){
                out.write("P\t"+BuiltInRegistries.POTION.getKey(p)+"\t"+p.name());
                for(var e:p.getEffects()) out.write("\t"+e.getEffect().getRegisteredName()+","+e.getAmplifier()+","+e.getDuration());
                out.write("\n");
            }
            for(var d:DyeColor.values()) out.write("D\t"+net.minecraft.world.item.component.FireworkExplosion.DEFAULT_COLOR_TINTS.pick(d)+"\t"+d.getName()+"\n");
            int n=0;
            for(var v:net.minecraft.world.entity.animal.fish.TropicalFish.COMMON_VARIANTS)
                out.write("F\t"+v.pattern().getSerializedName()+","+v.baseColor().getName()+","+v.patternColor().getName()+"\t"+net.minecraft.world.entity.animal.fish.TropicalFish.getPredefinedName(n++)+"\n");
            for(var t:lookup.lookupOrThrow(Registries.ENCHANTMENT).getOrThrow(net.minecraft.tags.EnchantmentTags.TOOLTIP_ORDER)) out.write("O\t"+t.getRegisteredName()+"\n");
            var attrCodec=net.minecraft.world.item.enchantment.effects.EnchantmentAttributeEffect.MAP_CODEC.codec().listOf();
            for(var h:lookup.lookupOrThrow(Registries.ENCHANTMENT).listElements().sorted(java.util.Comparator.comparing(x->x.key().identifier().toString())).toList()){
                var effects=h.value().getEffects(net.minecraft.world.item.enchantment.EnchantmentEffectComponents.ATTRIBUTES);
                var slots=h.value().definition().slots().stream().map(s->"\""+s.getSerializedName()+"\"").toList();
                out.write("R\tenchantment\t"+h.getRegisteredName()+"\t{description:"+component(h.value().description())+",max_level:"+h.value().getMaxLevel()
                     +",curse:"+(h.is(net.minecraft.tags.EnchantmentTags.CURSE)?1:0)+",slots:["+csv(slots)+"],effects:{\"minecraft:attributes\":"
                     +attrCodec.encodeStart(ops,effects).getOrThrow()+"}}\n");
            }
            for(var h:lookup.lookupOrThrow(Registries.INSTRUMENT).listElements().sorted(java.util.Comparator.comparing(x->x.key().identifier().toString())).toList())
                out.write("R\tinstrument\t"+h.getRegisteredName()+"\t{description:"+component(h.value().description())+"}\n");
            for(var h:lookup.lookupOrThrow(Registries.JUKEBOX_SONG).listElements().sorted(java.util.Comparator.comparing(x->x.key().identifier().toString())).toList())
                out.write("R\tjukebox_song\t"+h.getRegisteredName()+"\t{description:"+component(h.value().description())+"}\n");
            for(var h:lookup.lookupOrThrow(Registries.TRIM_MATERIAL).listElements().sorted(java.util.Comparator.comparing(x->x.key().identifier().toString())).toList())
                out.write("R\ttrim_material\t"+h.getRegisteredName()+"\t{description:"+component(h.value().description())+"}\n");
            for(var h:lookup.lookupOrThrow(Registries.TRIM_PATTERN).listElements().sorted(java.util.Comparator.comparing(x->x.key().identifier().toString())).toList())
                out.write("R\ttrim_pattern\t"+h.getRegisteredName()+"\t{description:"+component(h.value().description())+"}\n");
            for(var h:lookup.lookupOrThrow(Registries.BANNER_PATTERN).listElements().sorted(java.util.Comparator.comparing(x->x.key().identifier().toString())).toList())
                out.write("R\tbanner_pattern\t"+h.getRegisteredName()+"\t{translation_key:\""+h.value().translationKey()+"\"}\n");
            for(var h:lookup.lookupOrThrow(Registries.PAINTING_VARIANT).listElements().sorted(java.util.Comparator.comparing(x->x.key().identifier().toString())).toList())
                out.write("R\tpainting_variant\t"+h.getRegisteredName()+"\t"+net.minecraft.world.entity.decoration.painting.PaintingVariant.DIRECT_CODEC.encodeStart(ops,h.value()).getOrThrow()+"\n");
            for(var i:BuiltInRegistries.ITEM){
                var s=new ItemStack(i);
                var lines=new ArrayList<Component>();
                i.appendHoverText(s,context,net.minecraft.world.item.component.TooltipDisplay.DEFAULT,lines::add,TooltipFlag.NORMAL);
                for(var text:lines) out.write("I\t"+BuiltInRegistries.ITEM.getKey(i)+"\t"+component(text)+"\n");
            }
        }
    }
    static void tables() throws Exception {
        var lookup=Interaction.lookup;
        CreativeModeTabs.tryRebuildTabContents(FeatureFlags.DEFAULT_FLAGS,true,lookup);
        try(var out=Files.newBufferedWriter(Path.of("data/creative_tabs.tsv"))) {
            for(var t:CreativeModeTabs.tabs()){
                var key=BuiltInRegistries.CREATIVE_MODE_TAB.getKey(t);
                out.write("@\t"+t.getType()+"\t"+t.row()+"\t"+t.column()+"\t"+t.isAlignedRight()+"\t"+t.showTitle()+"\t"+t.canScroll()+"\t"
                      +t.getBackgroundTexture()+"\t"+((TranslatableContents)t.getDisplayName().getContents()).getKey()+"\t"+stack(t.getIconItem())+"\t"+key.getPath()+"\n");
                for(var s:t.getDisplayItems()) out.write(stack(s)+"\n");
                if(t.getType()==CreativeModeTab.Type.CATEGORY)
                    for(var s:t.getSearchTabDisplayItems()) if(!t.getDisplayItems().contains(s)) out.write("S\t"+stack(s)+"\n");
            }
            for(var name:BuiltInRegistries.ITEM.listTags().map(h->h.key().location().toString()).sorted().toList()) out.write("#"+name+"\n");
        }
        try(var out=Files.newBufferedWriter(Path.of("data/container_menus.tsv"))) {
            for(String word:(String[])Interaction.field(EnchantmentNames.class,"words").get(EnchantmentNames.getInstance())) out.write("W\t"+word+"\n");
            int tier=0;
            for(var row:BeaconBlockEntity.BEACON_EFFECTS){
                for(var e:row) out.write("B\t"+tier+"\t"+BuiltInRegistries.MOB_EFFECT.getId(e.value())+"\n");
                tier++;
            }
            for(int i=1;i<=4;i++) out.write("X\t"+i+"\t"+VillagerData.getMinXpPerLevel(i)+"\t"+VillagerData.getMaxXpPerLevel(i)+"\n");
            for(var item:BuiltInRegistries.ITEM) if(item instanceof SmithingTemplateItem t)
                out.write("S\t"+BuiltInRegistries.ITEM.getKey(item)+"\t"+csv(t.getBaseSlotEmptyIcons())+"\t"+csv(t.getAdditionalSlotEmptyIcons())+"\n");
            out.write("T\t"+csv((List<?>)Interaction.field(SmithingScreen.class,"EMPTY_SLOT_SMITHING_TEMPLATES").get(null))+"\n");
            out.write("F\t"+csv(Arrays.stream((int[])Interaction.field(BrewingStandScreen.class,"BUBBLELENGTHS").get(null)).boxed().toList())+"\n");
        }
        try(var out=Files.newBufferedWriter(Path.of("data/container_recipe_tabs.tsv"))){
            int type=0;
            for(Class<?> c:List.of(CraftingRecipeBookComponent.class,FurnaceScreen.class,BlastFurnaceScreen.class,SmokerScreen.class)){
                for(var o:(List<?>)Interaction.field(c,"TABS").get(null)){
                    var t=(RecipeBookComponent.TabInfo)o;
                    int cat=t.category() instanceof net.minecraft.world.item.crafting.RecipeBookCategory b ? BuiltInRegistries.RECIPE_BOOK_CATEGORY.getId(b) : -1;
                    out.write(type+"\t"+cat+"\t"+BuiltInRegistries.ITEM.getKey(t.primaryIcon().getItem())+"\t"+t.secondaryIcon().map(s->BuiltInRegistries.ITEM.getKey(s.getItem()).toString()).orElse("-")+"\n");
                }
                type++;
            }
            for(var d:DyeColor.values()) out.write("4\t"+net.minecraft.util.CommonColors.TEXTURE_TINT_COLORS.pick(d)+"\t"+d.getSerializedName()+"\t-\n");
        }
        try(var out=Files.newBufferedWriter(Path.of("data/container_slots.tsv"))){
            var p=Interaction.player;
            for(int i=-1;i<BuiltInRegistries.MENU.size();i++){
                var type=i<0?null:BuiltInRegistries.MENU.byId(i);
                var menu=i<0?p.inventoryMenu:type.create(i+1,p.getInventory());
                out.write((i<0?"minecraft:player":BuiltInRegistries.MENU.getKey(type))+"");
                var groups=new IdentityHashMap<Object,Integer>();
                for(var s:menu.slots) out.write("\t"+s.x+","+s.y+","+(s.getNoItemIcon()==null?"-":s.getNoItemIcon())+","+(s.isHighlightable()?1:0)
                    +","+groups.computeIfAbsent(s.container,k->groups.size())+","+(s.isFake()?1:0));
                out.write("\n");
            }
        }
    }
    static void test(BufferedWriter out,ItemStack s) throws Exception {
        String input=stack(s);
        for(var flag:List.of(TooltipFlag.NORMAL,TooltipFlag.ADVANCED)){
            out.write(input+"\t"+(flag.isAdvanced()?1:0));
            for(var line:s.getTooltipLines(context,Interaction.player,flag)) out.write("\t"+component(line));
            out.write("\n");
        }
    }
    static void variants(BufferedWriter out) throws Exception {
        int index=0;
        for(var i:BuiltInRegistries.ITEM) if(i!=Items.AIR){
            var s=new ItemStack(i);
            s.set(DataComponents.CUSTOM_NAME,Component.literal("서버 테스트").withStyle(net.minecraft.ChatFormatting.GOLD));
            s.set(DataComponents.LORE,new net.minecraft.world.item.component.ItemLore(List.of(
                Component.literal("Line 1 §lBold"),Component.translatable("container.inventory").withStyle(net.minecraft.ChatFormatting.GREEN))));
            s.set(DataComponents.DYED_COLOR,new net.minecraft.world.item.component.DyedItemColor(0x00AFF1));
            if(s.isDamageableItem()) s.setDamageValue(7);
            if(index%3==0) s.set(DataComponents.UNBREAKABLE,net.minecraft.util.Unit.INSTANCE);
            if(index%5==0) s.set(DataComponents.TOOLTIP_DISPLAY,net.minecraft.world.item.component.TooltipDisplay.DEFAULT
                    .withHidden(DataComponents.LORE,true).withHidden(DataComponents.ATTRIBUTE_MODIFIERS,true));
            if(index%11==0) s.set(DataComponents.TOOLTIP_DISPLAY,new net.minecraft.world.item.component.TooltipDisplay(true,true,new LinkedHashSet<>()));
            test(out,s);
            index++;
        }
        for(var e:Interaction.lookup.lookupOrThrow(Registries.ENCHANTMENT).listElements().sorted(java.util.Comparator.comparing(x->x.key().identifier().toString())).toList()) {
            for(int level=1;level<=e.value().getMaxLevel();level++) {
                var s=new ItemStack(Items.DIAMOND_PICKAXE);
                s.enchant(e,level);
                test(out,s);
            }
        }
        for(String patch:List.of(
            "diamond_sword;enchantments:{sharpness:4,binding_curse:1,unbreaking:3},repair_cost:7,damage:33",
            "diamond_chestplate;trim:{material:'minecraft:gold',pattern:'minecraft:spire'}",
            "leather_boots;dyed_color:15,tooltip_style:'server:rare',unbreakable:{}",
            "player_head;profile:{name:'Miner'}",
            "written_book;written_book_content:{title:'선물',author:'Alex',generation:2,pages:[]}",
            "firework_star;firework_explosion:{shape:'star',colors:[I;11743532,1234],fade_colors:[I;123],has_trail:1b,has_twinkle:1b}",
            "firework_rocket;fireworks:{flight_duration:3,explosions:[{shape:'star',colors:[I;1234]},{shape:'star',colors:[I;1234]},{shape:'burst'}]}",
            "tipped_arrow;potion_contents:{potion:'minecraft:healing',custom_name:'server',custom_effects:[{id:'minecraft:speed',duration:420,amplifier:2}]}",
            "bundle;bundle_contents:[{id:'minecraft:diamond',count:5},{id:'minecraft:apple',count:3}]",
            "shulker_box;container:[{slot:1,item:{id:'minecraft:bread',count:6}},{slot:3,item:{id:'minecraft:clock'}}]",
            "shield;base_color:'blue',banner_patterns:[{pattern:'minecraft:stripe_bottom',color:'red'}]",
            "crossbow;charged_projectiles:[{id:'minecraft:arrow'},{id:'minecraft:arrow'},{id:'minecraft:firework_rocket'}]",
            "filled_map;map_id:76",
            "compass;lodestone_tracker:{}",
            "beehive;bees:[],block_state:{honey_level:'4'}",
            "stone;can_break:{blocks:['minecraft:dirt','minecraft:stone']},can_place_on:{blocks:'minecraft:glass'}",
            "oak_sign;sign_text_front:{messages:['one','two','three','four']}",
            "decorated_pot;pot_decorations:{front:{id:'minecraft:brick'},left:{id:'minecraft:angler_pottery_sherd'}}",
            "stone;attribute_modifiers:[{type:'minecraft:armor',id:'server:bonus',amount:0.125d,operation:'add_multiplied_base'},{type:'minecraft:armor',id:'server:label',amount:1d,operation:'add_value',display:{type:'override',value:'Custom'}}]")){
            var a=patch.split(";",2);
            var input=TagParser.parseCompoundFully("{id:'minecraft:"+a[0]+"',count:1,components:{"+a[1]+"}}");
            test(out,ItemStack.CODEC.parse(ops,input).getOrThrow());
        }
    }
    static void run(Path dir) throws Exception {
        Interaction.setup();
        Interaction.Menus.loadRecipes();
        // 부트스트랩의 가상 레지스트리에는 그림과 마법 부여 태그가 없다.
        var packs=net.minecraft.server.packs.repository.ServerPacksSource.createVanillaTrustedRepository();
        packs.reload();
        packs.setSelected(List.of("vanilla"));
        try(var res=new net.minecraft.server.packs.resources.MultiPackResourceManager(net.minecraft.server.packs.PackType.SERVER_DATA,packs.openAllSelected())){
            var keys=Set.of(Registries.PAINTING_VARIANT,Registries.ENCHANTMENT,Registries.INSTRUMENT);
            var extra=new net.minecraft.core.RegistryAccess.ImmutableRegistryAccess(List.of(
                Interaction.variantRegistry(Interaction.lookup.lookupOrThrow(Registries.PAINTING_VARIANT)),
                Interaction.variantRegistry(Interaction.lookup.lookupOrThrow(Registries.INSTRUMENT)),
                Interaction.variantRegistry(Interaction.lookup.lookupOrThrow(Registries.ENCHANTMENT)))).freeze();
            net.minecraft.tags.TagLoader.loadTagsForExistingRegistries(res,extra).forEach(t->t.apply());
            var client=new ArrayList<net.minecraft.core.Registry<?>>();
            Interaction.access.registries().forEach(r->client.add(r.value()));
            extra.registries().forEach(r->client.add(r.value()));
            Interaction.access=new net.minecraft.core.RegistryAccess.ImmutableRegistryAccess(client).freeze();
            Interaction.set(net.minecraft.world.level.Level.class,Interaction.world,"registryAccess",Interaction.access);
            Interaction.lookup=net.minecraft.core.HolderLookup.Provider.create(java.util.stream.Stream.concat(
                Interaction.lookup.listRegistries().filter(r->!keys.contains(r.key())),extra.listRegistries()));
        }
        ops=Interaction.lookup.createSerializationContext(NbtOps.INSTANCE);
        context=Item.TooltipContext.of(Interaction.lookup);
        tables();
        tooltipTables();
        if(dir==null) return;  // 표만
        try(var out=Files.newBufferedWriter(dir.resolve("tooltips.tsv"))){
            for(var item:BuiltInRegistries.ITEM) if(item!=Items.AIR) test(out,new ItemStack(item));
            for(var t:CreativeModeTabs.tabs()) for(var s:t.getDisplayItems()) if(!s.getComponentsPatch().isEmpty()) test(out,s);
            variants(out);
        }
        ContainerGui.run(dir);
    }
    public static void main(String[] args) {
        try { var dir=args[0].equals("--tables")?null:Files.createDirectories(Path.of(args[0])); run(dir); }
        catch(Throwable e){e.printStackTrace();System.exit(1);}
        System.exit(0);
    }
}

// Gui와 같은 장치 대역으로 실제 메뉴 화면을 정점 업로드 직전까지 돌린다.
class ContainerGui {
    static class ClosingGui extends net.minecraft.client.gui.Gui {
        ClosingGui() { super(null,null,null); }
        @Override public void setScreen(net.minecraft.client.gui.screens.Screen screen) {
            if(screen!=null) throw new AssertionError("닫을 때 다른 화면을 열었음");
        }
    }
    static class Sounds extends Interaction.Quiet {
        final static List<String> log=new ArrayList<>();
        @Override public net.minecraft.client.sounds.SoundEngine.PlayResult play(net.minecraft.client.resources.sounds.SoundInstance sound) {
            try {
                var type=net.minecraft.client.resources.sounds.AbstractSoundInstance.class;
                log.add(sound.getIdentifier()+"\t"+Interaction.field(type,"volume").getFloat(sound)+"\t"+Interaction.field(type,"pitch").getFloat(sound));
            } catch(Exception e) { throw new RuntimeException(e); }
            return net.minecraft.client.sounds.SoundEngine.PlayResult.NOT_STARTED;
        }
    }
    static class Preview extends EntityRenderer<Entity,LivingEntityRenderState> {
        Preview() throws Exception { super(Fonts.blank(EntityRendererProvider.Context.class)); }
        public LivingEntityRenderState createRenderState() { return new LivingEntityRenderState(); }
        public void extractRenderState(Entity e,LivingEntityRenderState s,float partial) { s.boundingBoxHeight=e.getBbHeight(); }
        protected void finalizeRenderState(Entity e,LivingEntityRenderState s) {}
    }
    static class Dispatch extends EntityRenderDispatcher {
        Dispatch() { super(null,null,null,null,null,null,null,null,null,null,null); }
        Preview preview;
        @Override public <T extends Entity> EntityRenderer<? super T,?> getRenderer(T e) { return preview; }
    }
    static class NoLight extends com.mojang.blaze3d.platform.Lighting {
        @Override public void setupFor(Entry e) {}
    }
    static String encode(net.minecraft.network.protocol.Packet<?> packet) throws Exception {
        return HexFormat.of().formatHex(Interaction.encode(packet));
    }
    static net.minecraft.world.item.crafting.display.RecipeDisplayEntry example() {
        var input = new net.minecraft.world.item.crafting.display.SlotDisplay.ItemSlotDisplay(Items.OAK_LOG);
        var output = new net.minecraft.world.item.crafting.display.SlotDisplay.ItemSlotDisplay(Items.OAK_PLANKS);
        var table = new net.minecraft.world.item.crafting.display.SlotDisplay.ItemSlotDisplay(Items.CRAFTING_TABLE);
        var display = new net.minecraft.world.item.crafting.display.ShapelessCraftingRecipeDisplay(List.of(input),output,table);
        var id = new net.minecraft.world.item.crafting.display.RecipeDisplayId(106);
        return new net.minecraft.world.item.crafting.display.RecipeDisplayEntry(id,display,OptionalInt.empty(),
            net.minecraft.world.item.crafting.RecipeBookCategories.CRAFTING_BUILDING_BLOCKS,
            Optional.of(List.of(net.minecraft.world.item.crafting.Ingredient.of(Items.OAK_LOG))));
    }
    static void press(net.minecraft.client.gui.components.events.GuiEventListener to,net.minecraft.client.input.MouseButtonEvent e) {
        var mouse=(Gui.Mouse)Interaction.mc.mouseHandler;
        mouse.x=(int)e.x(); mouse.y=(int)e.y();
        to.mouseClicked(e,false);
    }
    static void recipes(Path dir) throws Exception {
        mouse(Interaction.mc);
        var recipe=example();
        var id=recipe.id();
        var display=recipe.display();
        var add = new net.minecraft.network.protocol.game.ClientboundRecipeBookAddPacket.Entry(recipe,false,true);
        var player=Interaction.player;
        player.containerMenu=player.inventoryMenu;
        player.inventoryMenu.setCarried(ItemStack.EMPTY);
        var book=new net.minecraft.client.ClientRecipeBook();
        Interaction.set(net.minecraft.client.player.LocalPlayer.class,player,"recipeBook",book);
        book.add(recipe);
        book.addHighlight(id);
        book.rebuildCollections();
        var trees=new net.minecraft.client.multiplayer.SessionSearchTrees();
        Interaction.set(net.minecraft.client.multiplayer.ClientPacketListener.class,Interaction.wire,"searchTrees",trees);
        trees.updateRecipes(book,Interaction.world);
        var screen=new InventoryScreen(player);
        screen.width=500; screen.height=300;
        Interaction.method(net.minecraft.client.gui.screens.Screen.class,"init").invoke(screen);
        var panel=(CraftingRecipeBookComponent)Interaction.field(AbstractRecipeBookScreen.class,"recipeBookComponent").get(screen);
        var packets=Interaction.wire.packets;
        var click=new net.minecraft.client.input.MouseButtonEvent(110,105,new net.minecraft.client.input.MouseButtonInfo(1,0));
        try(var out=Files.newBufferedWriter(dir.resolve("recipes.tsv"))){
            Sounds.log.clear();
            out.write(encode(new net.minecraft.network.protocol.game.ClientboundRecipeBookSettingsPacket(book.getBookSettings()))+"\n");
            out.write(encode(new net.minecraft.network.protocol.game.ClientboundRecipeBookAddPacket(List.of(add),true))+"\n");
            packets.clear();
            press(screen,new net.minecraft.client.input.MouseButtonEvent(267,129,click.buttonInfo()));
            press(panel,new net.minecraft.client.input.MouseButtonEvent(110,105,new net.minecraft.client.input.MouseButtonInfo(1,1)));
            for(var packet:packets) out.write(encode(packet)+"\n");
            if(packets.size()!=3) throw new IllegalStateException("recipe open "+packets);
            packets.clear();
            out.write(encode(new net.minecraft.network.protocol.game.ClientboundPlaceGhostRecipePacket(0,display))+"\n");
            panel.fillGhostRecipe(display);
            press(panel,click);
            press(panel,new net.minecraft.client.input.MouseButtonEvent(205,83,click.buttonInfo()));
            press(panel,click);
            player.getInventory().setItem(2,new ItemStack(Items.OAK_LOG));
            player.getInventory().setChanged();
            panel.tick();
            var chat=new net.minecraft.client.input.KeyEvent(23,'t',0,false);
            // 26.4 는 찾는 칸에 초점을 주는 일을 화면(AbstractRecipeBookScreen)이 한다
            screen.keyPressed(chat);
            screen.keyReleased(chat);
            "minecraft:oak_pla".codePoints().forEach(c->screen.charTyped(new net.minecraft.client.input.CharacterEvent(c)));
            press(panel,click);
            for(var packet:packets) out.write(encode(packet)+"\n");
            if(packets.size()!=2) throw new IllegalStateException("recipe filter "+packets);
            out.write(encode(new net.minecraft.network.protocol.game.ClientboundRecipeBookRemovePacket(List.of(id)))+"\n");
            book.remove(id);
            book.rebuildCollections();
            panel.recipesUpdated();
            packets.clear();
            press(panel,click);
            if(!packets.isEmpty()) throw new IllegalStateException("recipe remove "+packets);
            Files.write(dir.resolve("sounds.tsv"),Sounds.log);
        }
        try(var out=Files.newBufferedWriter(dir.resolve("stone.tsv"))) {
            var sync=Interaction.Menus.sync;
            out.write(encode(sync)+"\n");
            var ctx=net.minecraft.world.item.crafting.display.SlotDisplayContext.fromLevel(Interaction.world);
            for(var item:BuiltInRegistries.ITEM) {
                var set=sync.stonecutterRecipes().selectByInput(new ItemStack(item));
                if(set.isEmpty()) continue;
                out.write(BuiltInRegistries.ITEM.getKey(item).toString());
                for(var e:set.entries()) {
                    var s=e.recipe().optionDisplay().resolveForFirstStack(ctx);
                    out.write("\t"+BuiltInRegistries.ITEM.getKey(s.getItem())+"/"+s.getCount());
                }
                out.write("\n");
            }
        }
    }

    static AbstractContainerScreen<?> mount(String name,int width,int height) throws Exception {
        var p=Interaction.player;
        var inv=p.getInventory();
        int columns=switch(name){case "donkey" -> 5; case "llama" -> 3; default -> 0;};
        var pack=new net.minecraft.world.SimpleContainer(net.minecraft.world.inventory.AbstractMountInventoryMenu.getInventorySize(columns));
        var mob=BuiltInRegistries.ENTITY_TYPE.getValue(Gui.id(name)).create(Interaction.world,
            new net.minecraft.world.entity.EntitySpawnRequest(net.minecraft.world.entity.EntitySpawnReason.LOAD,true));
        AbstractContainerScreen<?> s;
        if(mob instanceof net.minecraft.world.entity.animal.equine.AbstractHorse h) {
            h.setTamed(true);
            var menu=new net.minecraft.world.inventory.HorseInventoryMenu(1,inv,pack,h,columns);
            s=new HorseInventoryScreen(menu,inv,h,columns);
        } else {
            var n=(net.minecraft.world.entity.animal.nautilus.AbstractNautilus)mob;
            n.setTame(true,false);
            var menu=new net.minecraft.world.inventory.NautilusInventoryMenu(1,inv,pack,n,columns);
            s=new NautilusInventoryScreen(menu,inv,n,columns);
        }
        p.containerMenu=s.getMenu();
        s.width=width; s.height=height;
        Interaction.method(net.minecraft.client.gui.screens.Screen.class,"init").invoke(s);
        return s;
    }
    static AbstractContainerScreen<?> screen(String name, int width, int height) throws Exception {
        if(name.startsWith("mount_")) return mount(name.substring(6),width,height);
        var p=Interaction.player;
        var inv=p.getInventory();
        var title=Component.translatable("container.chest");
        var type=BuiltInRegistries.MENU.getValue(Gui.id(name));
        var menu=name.equals("player")?p.inventoryMenu:type.create(1,inv);
        p.containerMenu=menu;
        AbstractContainerScreen<?> screen=switch(menu) {
            case net.minecraft.world.inventory.InventoryMenu player -> p.hasInfiniteMaterials()
                ? new CreativeModeInventoryScreen(p,FeatureFlags.VANILLA_SET,false) : new InventoryScreen(p);
            case net.minecraft.world.inventory.JukeboxMenu box -> new JukeboxScreen(box,inv,title);
            case net.minecraft.world.inventory.ChestMenu chest -> new ContainerScreen(chest,inv,title);
            case net.minecraft.world.inventory.DispenserMenu dispenser -> new DispenserScreen(dispenser,inv,title);
            case net.minecraft.world.inventory.HopperMenu hopper -> new HopperScreen(hopper,inv,title);
            case net.minecraft.world.inventory.ShulkerBoxMenu box -> new ShulkerBoxScreen(box,inv,title);
            case net.minecraft.world.inventory.CrafterMenu crafter -> new CrafterScreen(crafter,inv,title);
            case net.minecraft.world.inventory.BrewingStandMenu brewing -> new BrewingStandScreen(brewing,inv,title);
            case net.minecraft.world.inventory.GrindstoneMenu grind -> new GrindstoneScreen(grind,inv,title);
            case net.minecraft.world.inventory.CartographyTableMenu map -> new CartographyTableScreen(map,inv,title);
            case net.minecraft.world.inventory.StonecutterMenu stone -> new StonecutterScreen(stone,inv,title);
            case net.minecraft.world.inventory.CraftingMenu bench -> new CraftingScreen(bench,inv,title);
            case net.minecraft.world.inventory.FurnaceMenu furnace -> new FurnaceScreen(furnace,inv,title);
            case net.minecraft.world.inventory.BlastFurnaceMenu blast -> new BlastFurnaceScreen(blast,inv,title);
            case net.minecraft.world.inventory.SmokerMenu smoker -> new SmokerScreen(smoker,inv,title);
            case net.minecraft.world.inventory.MerchantMenu trader -> new MerchantScreen(trader,inv,title);
            case net.minecraft.world.inventory.AnvilMenu anvil -> new AnvilScreen(anvil,inv,title);
            case net.minecraft.world.inventory.BeaconMenu beacon -> new BeaconScreen(beacon,inv,title);
            case net.minecraft.world.inventory.LoomMenu loom -> new LoomScreen(loom,inv,title);
            case net.minecraft.world.inventory.EnchantmentMenu enchant -> new EnchantmentScreen(enchant,inv,title);
            case net.minecraft.world.inventory.SmithingMenu smith -> new SmithingScreen(smith,inv,title);
            default -> throw new IllegalArgumentException(name);
        };
        screen.width=width;
        screen.height=height;
        // 모루는 메뉴가 열리는 즉시 이름 칸에 커서가 깜박인다.
        Interaction.method(net.minecraft.client.gui.screens.Screen.class,"init").invoke(screen);
        if(screen instanceof AnvilScreen)
            Interaction.method(net.minecraft.client.gui.screens.Screen.class,"setInitialFocus").invoke(screen);
        return screen;
    }

    static Gui.Mouse mouse(net.minecraft.client.Minecraft mc) throws Exception {
        var mouse=Fonts.blank(Gui.Mouse.class);
        Interaction.set(net.minecraft.client.Minecraft.class,mc,"mouseHandler",mouse);
        Interaction.set(net.minecraft.client.Minecraft.class,mc,"lastInputType",net.minecraft.client.InputType.MOUSE);
        return mouse;
    }
    static void clicks(Path dir,boolean creative) throws Exception {
        var opts=Interaction.mc.options;
        var keyboard=com.mojang.blaze3d.platform.InputConstants.Type.KEYBOARD;
        opts.keyPickItem.setKey(com.mojang.blaze3d.platform.InputConstants.Type.MOUSE.getOrCreate(2));
        opts.keyInventory.setKey(keyboard.getOrCreate(8));
        opts.keySwapOffhand.setKey(keyboard.getOrCreate(9));
        opts.keyDrop.setKey(keyboard.getOrCreate(20));
        opts.keyChat.setKey(keyboard.getOrCreate(23));
        opts.keyRepeatRecipeOrTrade.setKey(keyboard.getOrCreate(21));
        for(int i=0;i<9;i++) opts.keyHotbarSlots[i].setKey(keyboard.getOrCreate(30+i));
        var p=Interaction.player;
        p.getInventory().clearContent();
        AbstractContainerScreen<?> s;
        if(creative) {
            Interaction.mc.gameMode.setLocalMode(net.minecraft.world.level.GameType.CREATIVE);
            s=new CreativeModeInventoryScreen(p,FeatureFlags.VANILLA_SET,false);
            s.width=400;
            s.height=300;
            Interaction.method(net.minecraft.client.gui.screens.Screen.class,"init").invoke(s);
        } else s=screen("generic_9x3",400,300);
        var menu=s.getMenu();
        if(!creative) {
            menu.getSlot(0).set(new ItemStack(Items.STONE,16));
            menu.getSlot(1).set(new ItemStack(Items.STONE,3));
            menu.getSlot(5).set(ItemStack.CODEC.parse(Containers.ops,TagParser.parseCompoundFully(
                "{id:'minecraft:bundle',components:{bundle_contents:[{id:'minecraft:apple',count:3},{id:'minecraft:stone',count:2}]}}")).getOrThrow());
        }
        var packets=Interaction.wire.packets;
        // 26.4 는 가리킨 칸을 그때그때 MouseHandler 의 자리로 찾고, 마지막으로 쓴 것이 마우스일 때만 가리킨 것으로 친다
        var mouse=mouse(Interaction.mc);
        try(var out=Files.newBufferedWriter(dir.resolve(creative?"clicks_creative.tsv":"clicks.tsv"))){
            class Events {
                int previousX,previousY;
                void event(String op,int index,int button,int mods,int twice,int code) throws Exception {
                    int x=index<0?3:(int)Interaction.field(AbstractContainerScreen.class,"leftPos").get(s)+menu.getSlot(index).x+8;
                    int y=index<0?3:(int)Interaction.field(AbstractContainerScreen.class,"topPos").get(s)+menu.getSlot(index).y+8;
                    if(index==-2) {x=142; y=65;}
                    if(index==-3) {x=284; y=234;}
                    mouse.x=x; mouse.y=y;
                    packets.clear();
                    var e=new net.minecraft.client.input.MouseButtonEvent(x,y,new net.minecraft.client.input.MouseButtonInfo(button,mods));
                    switch(op) {
                        case "P" -> s.mouseClicked(e,twice!=0);
                        case "R" -> s.mouseReleased(e);
                        case "D" -> s.mouseDragged(e,x-previousX,y-previousY);
                        case "K" -> s.keyPressed(new net.minecraft.client.input.KeyEvent(button,code,mods,false));
                        case "W" -> s.mouseScrolled(x,y,button/4.0,code/4.0);
                    }
                    previousX=x;
                    previousY=y;
                    var sent=new StringJoiner(",");
                    for(var packet:packets) sent.add(encode(packet));
                    out.write(op+"\t"+x+"\t"+y+"\t"+button+"\t"+mods+"\t"+twice+"\t"+code+"\t"+(packets.isEmpty()?"-":sent.toString())+"\n");
                }
                void click(int slot,int button,int mods,int twice) throws Exception {
                    event("P",slot,button,mods,twice,0);
                    event("R",slot,button,mods,twice,0);
                }
            }
            var events=new Events();
            if(creative) {
                events.click(0,1,0,0);
                events.click(45,1,0,0);
                events.click(1,3,0,0);
                events.click(1,3,0,0);
                events.click(2,1,1,0);
                events.click(46,1,0,0);
                events.click(3,2,0,0);
                events.click(47,3,0,0);
                events.click(-1,1,0,0);
                events.event("K",4,33,0,0,'4');
                events.event("K",5,9,0,0,'f');
                events.event("K",6,20,0,0,'q');
                events.event("K",7,20,64,0,'q');
                events.click(-2,1,0,0);
                events.event("K",0,34,0,0,'5');
                events.click(-3,1,0,0);
                // 왼손 칸과 버리는 칸. 26.4 는 이 탭에 숨은 다섯 칸(제작)을 넣지 않아 차례가 다섯씩 당겨졌다
                events.click(40,1,0,0);
                events.click(41,1,0,0);
                events.click(41,1,1,0);
                events.event("K",41,41,0,0,27);
                s.removed();
                Interaction.mc.gameMode.setLocalMode(net.minecraft.world.level.GameType.SURVIVAL);
                return;
            }
            events.click(0,3,0,0);
            events.click(2,1,0,0);
            events.click(2,1,1,0);
            events.click(0,1,0,0);
            events.event("P",2,3,0,0,0);
            events.event("D",3,3,0,0,0);
            events.event("R",3,3,0,0,0);
            events.click(4,1,0,0);
            for(int i=0;i<2;i++) events.event("K",1,9,0,0,'f');
            for(int i=0;i<2;i++) events.event("K",1,30,0,0,'1');
            events.event("K",1,20,0,0,'q');
            events.event("K",1,20,64,0,'q');
            events.click(4,1,0,0);
            events.click(4,1,0,1);
            events.click(-1,3,0,0);
            events.click(-1,1,0,0);
            for(int v:new int[]{1,2,1,4,-4,-12,4}) events.event("W",5,0,0,0,v);
            for(int v:new int[]{4,4,-4}) events.event("W",5,v,0,0,0);
            events.event("K",5,8,0,0,'e');
        }
    }
    @SuppressWarnings("unchecked")
    static void frame(BufferedWriter out, net.minecraft.client.Minecraft mc, int w, int h, int scale, String name) throws Exception {
        var window=mc.getWindow();
        Gui.set(window,"framebufferWidth",w);
        Gui.set(window,"framebufferHeight",h);
        window.setGuiScale(scale);
        var ws=mc.gameRenderer.gameRenderState().windowRenderState;
        ws.guiScale=scale; ws.width=w; ws.height=h;
        boolean tip=name.startsWith("tip_"), preview=name.equals("split");
        boolean creative=name.equals("creative"), ghost=name.equals("ghost");
        var book=mc.player.getRecipeBook();
        if(creative) Interaction.mc.gameMode.setLocalMode(net.minecraft.world.level.GameType.CREATIVE);
        var entry=example();
        if(ghost) {
            book.setOpen(net.minecraft.world.inventory.RecipeBookType.CRAFTING,true);
            book.add(entry);
            book.rebuildCollections();
        }
        var s=screen(tip || preview?"generic_9x3":creative || ghost?"player":name,window.getGuiScaledWidth(),window.getGuiScaledHeight());
        if(ghost) {
            var panel=Interaction.field(AbstractRecipeBookScreen.class,"recipeBookComponent").get(s);
            Interaction.set(RecipeBookComponent.class,panel,"minecraft",Interaction.mc);
            ((InventoryScreen)s).fillGhostRecipe(entry.display());
        }
        var slot=s.getMenu().getSlot(0);
        if(s.getMenu() instanceof net.minecraft.world.inventory.AbstractFurnaceMenu furnace){
            int[] values={111,200,35,101};
            for(int i=0;i<values.length;i++) furnace.setData(i,values[i]);
        }
        mc.options.advancedItemTooltips=name.equals("tip_sword");
        if(tip) {
            String item=switch(name) {
                case "tip_sword" -> "id:'minecraft:diamond_sword',components:{damage:17,custom_name:'검 §eSword',lore:['Line §a1','Line 2'],tooltip_style:'server:rare'}";
                case "tip_potion" -> "id:'minecraft:lingering_potion',components:{potion_contents:{potion:'minecraft:strong_swiftness'}}";
                case "tip_bundle" -> "id:'minecraft:bundle',components:{bundle_contents:[{id:'minecraft:apple',count:21},{id:'minecraft:stone',count:38}]}";
                case "tip_empty" -> "id:'minecraft:red_bundle'";
                default -> throw new IllegalArgumentException(name);
            };
            slot.set(ItemStack.CODEC.parse(Containers.ops,TagParser.parseCompoundFully("{count:1,"+item+"}")).getOrThrow());
        }
        int x=(int)Interaction.field(AbstractContainerScreen.class,"leftPos").get(s)+slot.x+8;
        int y=(int)Interaction.field(AbstractContainerScreen.class,"topPos").get(s)+slot.y+8;
        if(preview) {
            s.getMenu().setCarried(new ItemStack(Items.STONE,17));
            slot.set(new ItemStack(Items.STONE,61));
            var left=new net.minecraft.client.input.MouseButtonInfo(1,0);
            var start=new net.minecraft.client.input.MouseButtonEvent(x,y,left);
            var mouse=mouse(mc);
            mouse.x=x; mouse.y=y;
            s.mouseClicked(start,false);
            s.mouseDragged(start,0,0);
            mouse.x=x+=18;
            s.mouseDragged(new net.minecraft.client.input.MouseButtonEvent(x,y,left),18,0);
        }
        var state=new net.minecraft.client.renderer.state.gui.GuiRenderState();
        var g=new net.minecraft.client.gui.GuiGraphicsExtractor(mc,state,x,y);
        Gui.draw(mc,s,g,.25f);
        // 3D 모델 자체는 별도 렌더러가 그린다. 실제 위치와 배율, 클립을 보존해 캐시된 그림처럼 합성한다.
        for(Object node:(List<?>)Gui.get(state,"strata")) for(;node!=null;node=Gui.get(node,"up")) {
            var list=(List<net.minecraft.client.renderer.state.gui.pip.PictureInPictureRenderState>)Gui.get(node,"picturesInPictureStates");
            if(list!=null) list.replaceAll(p->new net.minecraft.client.renderer.state.gui.pip.GuiSkinRenderState(
                null,Gui.id("skin"),0,0,0,p.x0(),p.y0(),p.x1(),p.y1(),p.scale(),p.scissorArea(),p.bounds()));
        }
        String extra=tip?"\t"+Containers.stack(slot.getItem()):"";
        if(ghost) {
            var add=new net.minecraft.network.protocol.game.ClientboundRecipeBookAddPacket.Entry(entry,false,false);
            extra="\t"+encode(new net.minecraft.network.protocol.game.ClientboundRecipeBookSettingsPacket(book.getBookSettings()))+
                "\t"+encode(new net.minecraft.network.protocol.game.ClientboundRecipeBookAddPacket(List.of(add),true))+
                "\t"+encode(new net.minecraft.network.protocol.game.ClientboundPlaceGhostRecipePacket(0,entry.display()));
            Interaction.set(net.minecraft.client.player.LocalPlayer.class,mc.player,"recipeBook",new net.minecraft.client.ClientRecipeBook());
        }
        if(creative) {
            s.removed();
            Interaction.mc.gameMode.setLocalMode(net.minecraft.world.level.GameType.SURVIVAL);
        }
        var rows=new StringBuilder("F\t"+name+"\t"+w+"\t"+h+"\t"+scale+"\t"+x+"\t"+y+extra+"\n");
        var keys=new TreeMap<String,Integer>();
        Gui.extractElements(rows,state);
        Gui.extractDraws(rows,keys,state,scale);
        for(var e:keys.entrySet()) out.write("T\t"+e.getKey()+"\t"+e.getValue()+"\n");
        out.append(rows).append("Z\n");
    }
    static void pack(Path dir, BufferedWriter out,List<Path> paths,int num) throws Exception {
        var stack=new ArrayList<>(Fonts.openPack("vanilla",paths.getFirst()));
        stack.addAll(Fonts.openPack("assets",Path.of("build/fonts/assets")));
        if(num!=0) stack.addAll(Fonts.openPack("extra",paths.get(num)));
        try(var resources=new Gui.GuiResources(stack)) {
            Fonts.loadFonts(resources,false,false);
            var mc=net.minecraft.client.Minecraft.getInstance();
            Gui.option(mc,"textureFiltering",net.minecraft.client.TextureFilteringMethod.NONE);
            Gui.set(mc,"font",Fonts.font);
            Interaction.set(net.minecraft.client.Minecraft.class,Interaction.mc,"font",Fonts.font);
            mc.gameMode=Interaction.mc.gameMode;
            mc.level=Interaction.world;
            mc.player=Interaction.player;
            mc.player.inventoryMenu.setCarried(ItemStack.EMPTY);
            Interaction.set(net.minecraft.world.entity.LivingEntity.class,mc.player,"activeEffects",new HashMap<>());
            var dispatch=new Dispatch();
            dispatch.preview=Fonts.blank(Preview.class);
            Gui.set(mc,"entityRenderDispatcher",dispatch);
            Gui.set(mc.options,"keyPickItem",Interaction.mc.options.keyPickItem);
            // 양쪽 모두 2D 검사에서 아이템 모델은 같은 빈 아틀라스 칸을 쓴다.
            Gui.set(mc,"itemModelResolver",new net.minecraft.client.renderer.item.ItemModelResolver(null) {
                @Override public void appendItemLayers(net.minecraft.client.renderer.item.ItemStackRenderState out,ItemStack stack,
                    ItemDisplayContext context,net.minecraft.world.level.Level level,net.minecraft.world.entity.ItemOwner owner,int seed) {}
            });
            Gui.set(mc,"window",Fonts.blank(com.mojang.blaze3d.platform.Window.class));
            Gui.set(mc,"textInputManager",new com.mojang.blaze3d.platform.TextInputManager(mc.getWindow()){
                @Override public void onTextInputFocusChange(Object owner, boolean focused) {}
                @Override public void setTextInputArea(int x0,int y0,int x1,int y1) {}
            });
            Gui.set(mc,"gui",Fonts.blank(net.minecraft.client.gui.Gui.class));
            Gui.set(mc.gui,"hud",Fonts.blank(net.minecraft.client.gui.Hud.class));
            Gui.set(mc,"deltaTracker",Fonts.blank(net.minecraft.client.DeltaTracker.Timer.class));
            mouse(mc);
            var renderer=Fonts.blank(net.minecraft.client.renderer.GameRenderer.class);
            var models=Fonts.blank(net.minecraft.client.resources.model.ModelManager.class);
            Gui.set(models,"entityModelSet",net.minecraft.client.model.geom.EntityModelSet.vanilla());
            Gui.set(mc,"modelManager",models);
            Gui.set(renderer,"lighting",Fonts.blank(NoLight.class));
            Gui.set(mc,"gameRenderer",renderer);
            Gui.set(renderer,"mainCamera",Fonts.blank(net.minecraft.client.Camera.class));
            Gui.set(renderer,"gameRenderState",new net.minecraft.client.renderer.state.GameRenderState());
            Gui.set(renderer,"useUiLightmap",true);
            var gui=net.minecraft.data.AtlasIds.GUI;
            var loader=new net.minecraft.client.renderer.texture.SpriteLoader(net.minecraft.client.renderer.Sheets.GUI_SHEET,16384);
            var p=loader.loadAndStitch(resources,gui,0,Runnable::run,Set.of(net.minecraft.client.resources.metadata.gui.GuiMetadataSection.TYPE)).join();
            p.readyForUpload().join();
            try(var light=new net.minecraft.client.renderer.UiLightmap();
                var textures=new net.minecraft.client.renderer.texture.TextureManager(resources);
                var atlases=new net.minecraft.client.resources.model.sprite.AtlasManager(textures,0)) {
                Gui.set(renderer,"uiLightmap",light);
                Gui.set(mc,"atlasManager",atlases);
                Gui.set(mc,"textureManager",textures);
                var atlas=atlases.getAtlasOrThrow(gui);
                Gui.set(atlas,"texturesByName",p.regions());
                Gui.set(atlas,"missingSprite",p.regions().get(net.minecraft.client.renderer.texture.MissingTextureAtlasSprite.getLocation()));
                Fonts.texture(textures,atlas,Gui.texture("minecraft:gui"));
                out.write("P\t"+num+"\n");
                for(var lang:List.of("en_us","ko_kr")) {
                    var codes=lang.equals("en_us")?List.of(lang):List.of("en_us",lang);
                    net.minecraft.locale.Language.inject(net.minecraft.client.resources.language.ClientLanguage.loadFrom(resources,codes,false));
                    out.write("L\t"+lang+"\n");
                    for(int[] v:new int[][]{{853,479,1},{1280,720,2},{1367,769,3},{1920,1080,4}})
                        for(String name:List.of("generic_9x1","generic_9x2","generic_9x3","generic_9x4","generic_9x5","generic_9x6",
                                                "generic_3x3","hopper","shulker_box","crafter_3x3","brewing_stand","grindstone","cartography_table",
                                                "stonecutter","crafting","furnace","blast_furnace","smoker","merchant","anvil","beacon",
                                                "loom","enchantment","smithing","player","tip_sword","tip_potion","tip_empty","tip_bundle","split",
                                                "creative","ghost","mount_horse","mount_donkey","mount_llama","mount_nautilus","jukebox"))
                            frame(out,mc,v[0],v[1],v[2],name);
                }
                if(num==2) {
                    var client=net.minecraft.client.Minecraft.class;
                    Interaction.set(client,Interaction.mc,"font",Fonts.font);
                    Interaction.set(client,Interaction.mc,"window",mc.getWindow());
                    Interaction.set(client,Interaction.mc,"textInputManager",new com.mojang.blaze3d.platform.TextInputManager(mc.getWindow()) {
                        @Override public void onTextInputFocusChange(Object owner,boolean focused) {}
                        @Override public void setTextInputArea(int x0,int y0,int x1,int y1) {}
                    });
                    Interaction.set(client,null,"instance",Interaction.mc);
                    try {
                        clicks(dir,true);
                        Interaction.player.getInventory().clearContent();
                        Interaction.player.containerMenu=Interaction.player.inventoryMenu;
                        recipes(dir);
                        Interaction.player.getInventory().clearContent();
                    } finally {
                        Interaction.set(client,null,"instance",mc);
                    }
                }
            } finally {
                for(var sprite:p.regions().values()) sprite.contents().close();
                Fonts.fonts.close();
            }
        }
    }
    static void run(Path dir) throws Exception {
        Interaction.set(net.minecraft.client.Minecraft.class,Interaction.mc,"soundManager",Fonts.blank(Sounds.class));
        Interaction.set(net.minecraft.client.Minecraft.class,Interaction.mc,"gui",Fonts.blank(ClosingGui.class));
        clicks(dir,false);
        Interaction.player.getInventory().clearContent();
        Interaction.set(net.minecraft.client.player.LocalPlayer.class,Interaction.player,"recipeBook",new net.minecraft.client.ClientRecipeBook());
        com.mojang.blaze3d.systems.RenderSystem.initRenderThread();
        Fonts.installDevice();
        net.minecraft.client.core.registries.BuiltInClientRegistries.bootStrap();
        var paths=Files.readAllLines(Path.of("dev/packs.txt")).stream().filter(s->!s.isBlank()).map(s->Path.of(s.split("\t")[1])).toList();
        try(var out=Files.newBufferedWriter(dir.resolve("gui.tsv"))){
            Gui.sortKeys(out);
            for(int i=0;i<3;i++) pack(dir,out,paths,i);
        }
    }
}
