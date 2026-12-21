<!--
This program is free software: you can redistribute it and/or modify it under
the terms of the GNU General Public License as published by the Free Software
Foundation, either version 3 of the License, or (at your option) any later
version.

This program is distributed in the hope that it will be useful, but WITHOUT
ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
FOR A PARTICULAR PURPOSE. See the GNU General Public License for more
details.

You should have received a copy of the GNU General Public License along with
this program. If not, see <https://www.gnu.org/licenses/>.
-->

<script lang="ts">
  import MoonIcon from "@lucide/svelte/icons/moon"
  import SunIcon from "@lucide/svelte/icons/sun"
  import { resetMode, setMode } from "mode-watcher"
  import { buttonVariants } from "./ui/button"
  import MenuContent from "./ui/dropdown-menu/dropdown-menu-content.svelte"
  import MenuItem from "./ui/dropdown-menu/dropdown-menu-item.svelte"
  import MenuTrigger from "./ui/dropdown-menu/dropdown-menu-trigger.svelte"
  import Menu from "./ui/dropdown-menu/dropdown-menu.svelte"
</script>

<Menu>
  <MenuTrigger class={buttonVariants({ variant: "outline", size: "icon" })}>
    <SunIcon
      class="h-[1.2rem] w-[1.2rem] scale-100 rotate-0 !transition-all dark:scale-0 dark:-rotate-90"
    />
    <MoonIcon
      class="absolute h-[1.2rem] w-[1.2rem] scale-0 rotate-90 !transition-all dark:scale-100 dark:rotate-0"
    />
    <span class="sr-only">Toggle theme</span>
  </MenuTrigger>
  <MenuContent align="end">
    <MenuItem onclick={() => setMode("light")}>Light</MenuItem>
    <MenuItem onclick={() => setMode("dark")}>Dark</MenuItem>
    <MenuItem onclick={() => resetMode()}>System</MenuItem>
  </MenuContent>
</Menu>
