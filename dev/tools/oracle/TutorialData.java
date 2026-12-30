import java.nio.file.*;
import net.minecraft.client.tutorial.*;
import net.minecraft.network.chat.Component;
import net.minecraft.network.chat.contents.TranslatableContents;
import net.minecraft.SharedConstants;
import net.minecraft.server.Bootstrap;
import net.minecraft.client.player.ClientInput;
import net.minecraft.core.Holder;
import net.minecraft.tags.BlockTags;
import net.minecraft.tags.ItemTags;
import net.minecraft.world.item.Items;
import net.minecraft.world.item.ItemStack;
import net.minecraft.world.level.block.Blocks;

// dev/tools/oracle.sh TutorialData src/gen/tutorial.h
// dev/tools/oracle.sh TutorialData --check build/tutorial/check.tsv
public class TutorialData {
    static class Probe extends Tutorial {
        TutorialSteps step;
        Probe() { super(null, null); }
        public void setStep(TutorialSteps step) { this.step = step; }
        public boolean isSurvival() { return true; }
    }
    @SuppressWarnings("deprecation")
    static void check(Path path) throws Exception {
        var bind = Holder.Reference.class.getDeclaredMethod("bindTags", java.util.Collection.class);
        bind.setAccessible(true);
        net.minecraft.core.registries.BuiltInRegistries.DATA_COMPONENT_INITIALIZERS.build(net.minecraft.data.registries.VanillaRegistries.createWorldLookup()).forEach(net.minecraft.core.component.DataComponentInitializers.PendingComponents::apply);
        bind.invoke(Items.OAK_LOG.builtInRegistryHolder(), java.util.List.of(ItemTags.LOGS, ItemTags.COMPLETES_FIND_TREE_TUTORIAL));
        bind.invoke(Items.OAK_PLANKS.builtInRegistryHolder(), java.util.List.of(ItemTags.PLANKS));
        bind.invoke(Blocks.OAK_LOG.builtInRegistryHolder(), java.util.List.of(BlockTags.LOGS));
        var probe = new Probe();
        try (var out = Files.newBufferedWriter(path)) {
            probe.step = TutorialSteps.MOVEMENT;
            var move = probe.step.create(probe);
            var input = new ClientInput();
            input.makeJump();
            for (int i = 0; i < 55 && probe.step == TutorialSteps.MOVEMENT; i++) {
                double delta = i < 7 ? 0.01 : 0.02;
                move.onMouse(delta, 0);
                move.onInput(input);
                move.tick();
                out.write("move\t" + delta + "\t" + probe.step.getName() + "\n");
            }
            for (var step : java.util.List.of(TutorialSteps.FIND_TREE, TutorialSteps.PUNCH_TREE, TutorialSteps.CRAFT_PLANKS)) {
                probe.step = step;
                var item = step == TutorialSteps.CRAFT_PLANKS ? Items.OAK_PLANKS : Items.OAK_LOG;
                step.create(probe).onGetItem(new ItemStack(item));
                out.write("item\t" + step.getName() + "\t" + probe.step.getName() + "\n");
            }
            probe.step = TutorialSteps.PUNCH_TREE;
            var punch = probe.step.create(probe);
            for (float progress : new float[]{0, .5f, -1, 1}) {
                punch.onDestroyBlock(null, null, Blocks.OAK_LOG.defaultBlockState(), progress);
                out.write("punch\t" + progress + "\t" + probe.step.getName() + "\n");
            }
            probe.step.create(probe).onOpenInventory();
            out.write("open\t0\t" + probe.step.getName() + "\n");
        }
    }
    static Object get(Class<?> type, String name) throws Exception {
        var field = type.getDeclaredField(name);
        field.setAccessible(true);
        return field.get(null);
    }
    static String key(Class<?> type, String name) throws Exception {
        var component = (Component)get(type, name);
        return ((TranslatableContents)component.getContents()).getKey();
    }
    public static void main(String[] args) throws Exception {
        SharedConstants.tryDetectVersion();
        Bootstrap.bootStrap();
        if (args[0].equals("--check")) { check(Path.of(args[1])); return; }
        StringBuilder b = new StringBuilder("#pragma once\n// dev/tools/oracle/TutorialData.java\nnamespace mc::tutorial_data {\n");
        b.append("enum Step {");
        for (var step : TutorialSteps.values()) b.append(" ").append(step.getName()).append(",");
        b.append(" };\nstruct Hint { const char *name, *title, *description; int delay; };\nconstexpr Hint hints[] = {\n");
        var movement = MovementTutorialStepInstance.class;
        for (var step : TutorialSteps.values()) {
            var type = step.create(null).getClass();
            if (step == TutorialSteps.NONE) {
                b.append("    {\"").append(step.getName()).append("\", nullptr, nullptr, 0},\n");
                continue;
            }
            var prefix = step == TutorialSteps.CRAFT_PLANKS ? "CRAFT_" : step == TutorialSteps.MOVEMENT ? "MOVE_" : "";
            var delay = get(type, type == movement ? "MOVE_HINT_DELAY" : "HINT_DELAY");
            b.append("    {\"").append(step.getName()).append("\", \"").append(key(type, prefix + "TITLE"))
                .append("\", \"").append(key(type, prefix + "DESCRIPTION")).append("\", ").append(delay).append("},\n");
        }
        b.append("};\nconstexpr Hint look{\"\", \"").append(key(movement, "LOOK_TITLE")).append("\", \"")
            .append(key(movement, "LOOK_DESCRIPTION")).append("\", ").append(get(movement, "LOOK_HINT_DELAY")).append("};\n");
        b.append("constexpr int moveTime = ").append(get(movement, "MINIMUM_TIME_MOVED")).append(", lookTime = ")
            .append(get(movement, "MINIMUM_TIME_LOOKED")).append(";\n}\n");
        Files.writeString(Path.of(args[0]), b);
    }
}
